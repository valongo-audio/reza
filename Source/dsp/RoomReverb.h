#pragma once

// Stereo short Room / Plate drum reverb for Reza:
//   Input HPF (60..1200 Hz) -> 2x Stereo Schroeder Allpass Diffusers
//   -> 4x4 Orthogonal Hadamard FDN (fixed buffers up to 96 kHz, linear-interpolated Size,
//      in-loop 1-pole LP Damping) -> Decorrelated Stereo Out -> DC Blocker -> Smoothed Return.
// Pure C++17, zero JUCE dependency, zero allocations, zero locks, exact 0% bypass (zero CPU/noise).

#include "DspPrimitives.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace reza::dsp
{

/** Normalized/plain control snapshot for the Space / Room send bus. */
struct RoomControl
{
    float size01   = 0.38f;  // 0 .. 1 (RT60 ~0.18 s tight room .. ~1.35 s plate/room)
    float damp01   = 0.45f;  // 0 .. 1 (0 = bright plate, 1 = dark wood room)
    float hpfHz    = 180.0f; // 60 .. 1200 Hz input high-pass
    float return01 = 0.35f;  // 0 .. 1 (0 = exact bypass)
};

/** Fixed-buffer stereo drum room / plate reverb with exact 0% bypass and auto-sleep. */
class RoomReverb
{
public:
    RoomReverb() noexcept { prepare (44100.0); }

    void prepare (double sr) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        const float fs = static_cast<float> (sampleRate);

        hpfL.prepare (sampleRate);
        hpfR.prepare (sampleRate);
        dcL.prepare (sampleRate);
        dcR.prepare (sampleRate);

        sizeSmooth.prepare (sampleRate, 18.0f);
        dampSmooth.prepare (sampleRate, 10.0f);
        hpfSmooth.prepare (sampleRate, 8.0f);
        returnSmooth.prepare (sampleRate, 6.0f);

        // Input allpass diffuser delay lengths in samples (mutually prime-ish, subtle L/R stereo decorrelation)
        apDelayLen[0][0] = clampApLen (static_cast<int> (std::lround (fs * 0.00283f))); // L stage 1: 2.83 ms
        apDelayLen[0][1] = clampApLen (static_cast<int> (std::lround (fs * 0.00671f))); // L stage 2: 6.71 ms
        apDelayLen[1][0] = clampApLen (static_cast<int> (std::lround (fs * 0.00317f))); // R stage 1: 3.17 ms
        apDelayLen[1][1] = clampApLen (static_cast<int> (std::lround (fs * 0.00743f))); // R stage 2: 7.43 ms

        sleepThresholdSamples = std::max (256, static_cast<int> (std::lround (sampleRate * 0.060))); // 60 ms silence -> sleep
        panicFadeSamples = std::max (1.0f, fs * 0.004f); // 4 ms click-free MIDI Panic fade (outlasts 3 ms voice choke)

        reset();
    }

    void reset() noexcept
    {
        clearBuffers();
        sizeSmooth.snap (0.38f);
        dampSmooth.snap (0.45f);
        hpfSmooth.snap (180.0f);
        returnSmooth.snap (0.35f);
        lastHpfHz = -1.0f;
        lastDamp01 = -1.0f;
        dampCoeff = onePoleCoeff (5800.0f, static_cast<float> (sampleRate));
        paramsInitialized = false;
        tankActive = false;
        silentSamples = 0;
        panicFading = false;
        panicSilenced = false;
        panicGain = 1.0f;
        panicStep = 0.0f;
    }

    /** Click-free 4 ms panic fade-out (called on MIDI CC 120 / CC 123 All Sound / Notes Off). */
    void triggerPanicFade() noexcept
    {
        if (! tankActive)
        {
            panicSilenced = true;
            return;
        }
        panicFading = true;
        panicSilenced = false;
        panicStep = panicGain / std::max (1.0f, panicFadeSamples);
    }

    /** Cancels an active panic fade/silence latch when a fresh note arrives after MIDI Panic. */
    void cancelPanicFade() noexcept
    {
        panicSilenced = false;
        if (panicFading)
        {
            panicFading = false;
            panicGain = 1.0f;
            panicStep = 0.0f;
        }
    }

    bool isActive() const noexcept { return tankActive; }

    /**
     * Processes one stereo send sample into stereo wet return (outL, outR).
     * Guarantees exact (0.0f, 0.0f) output and zero FDN/filter CPU when Return == 0% or tank is idle.
     */
    void processSample (float sendL, float sendR, const RoomControl& ctrl, float& outL, float& outR) noexcept
    {
        const float targetSize = clampf (ctrl.size01, 0.0f, 1.0f);
        const float targetDamp = clampf (ctrl.damp01, 0.0f, 1.0f);
        const float targetHpf  = clampf (ctrl.hpfHz, 60.0f, 1200.0f);
        const float targetRet  = clampf (ctrl.return01, 0.0f, 1.0f);

        if (! paramsInitialized)
        {
            sizeSmooth.snap (targetSize);
            dampSmooth.snap (targetDamp);
            hpfSmooth.snap (targetHpf);
            returnSmooth.snap (targetRet);
            hpfL.setParams (targetHpf, 0.707f);
            hpfR.setParams (targetHpf, 0.707f);
            lastHpfHz = targetHpf;
            updateDampCoeff (targetDamp);
            paramsInitialized = true;
        }
        else
        {
            sizeSmooth.setTarget (targetSize);
            dampSmooth.setTarget (targetDamp);
            hpfSmooth.setTarget (targetHpf);
            returnSmooth.setTarget (targetRet);
        }

        const float ret  = returnSmooth.next();
        const float size = sizeSmooth.next();
        const float damp = dampSmooth.next();
        const float hpf  = hpfSmooth.next();

        // Exact 0% bypass when Return is fully off (zero CPU, zero residual noise)
        if (targetRet <= 1.0e-5f && ret <= 1.0e-5f)
        {
            if (tankActive)
            {
                clearBuffers();
                tankActive = false;
                silentSamples = 0;
                panicFading = false;
                panicGain = 1.0f;
                panicStep = 0.0f;
            }
            outL = 0.0f;
            outR = 0.0f;
            return;
        }

        const float inL = (panicFading || panicSilenced) ? 0.0f : sanitize (sendL);
        const float inR = (panicFading || panicSilenced) ? 0.0f : sanitize (sendR);
        const float inPeak = std::max (std::fabs (inL), std::fabs (inR));

        if (! panicFading && ! panicSilenced && inPeak > 1.0e-5f)
        {
            tankActive = true;
            silentSamples = 0;
        }

        // Exact 0% bypass when no voices send to Room and the tank has decayed to silence
        if (! tankActive)
        {
            outL = 0.0f;
            outR = 0.0f;
            return;
        }

        // 1. Input High-Pass Filter (keeps sub-bass clean)
        if (std::fabs (hpf - lastHpfHz) > std::max (0.5f, lastHpfHz * 0.005f))
        {
            hpfL.setParams (hpf, 0.707f);
            hpfR.setParams (hpf, 0.707f);
            lastHpfHz = hpf;
        }

        float dL = sanitize (hpfL.processHP (inL));
        float dR = sanitize (hpfR.processHP (inR));

        // 2. Two cascaded Schroeder Allpass Diffusers per channel (instant smooth early density)
        dL = processAllpass (0, 0, dL, 0.60f);
        dL = processAllpass (0, 1, dL, 0.56f);
        dR = processAllpass (1, 0, dR, 0.60f);
        dR = processAllpass (1, 1, dR, 0.56f);

        // 3. 4x4 Orthogonal Hadamard FDN with continuous Size scaling and in-loop LP damping
        if (std::fabs (damp - lastDamp01) > 1.0e-3f)
            updateDampCoeff (damp);

        const float fs = static_cast<float> (sampleRate);
        const float invFs = 1.0f / fs;
        const float sizeScale = 0.48f + 0.52f * size;
        const float rt60Sec   = expRange (size, 0.24f, 1.55f);

        std::array<float, kNumLanes> y {};
        std::array<float, kNumLanes> fb {};
        float tankPeak = inPeak;

        for (std::size_t i = 0; i < kNumLanes; ++i)
        {
            const float delaySamples = clampf (kBaseDelaySec[i] * sizeScale * fs, 16.0f, static_cast<float> (kFdnBufSize - 4));
            const float raw = readFdnLinear (i, delaySamples);
            y[i] = raw;

            // In-loop 1-pole LP damping (strictly passive, |H| <= 1)
            dampState[i] = sanitize (dampState[i] + dampCoeff * (raw - dampState[i]));
            const float damped = dampState[i];

            // Exact per-line RT60 feedback gain so decay time stays consistent across 44.1 / 48 / 96 kHz
            const float tauSec = delaySamples * invFs;
            const float g = clampf (std::pow (10.0f, -3.0f * tauSec / rt60Sec), 0.12f, 0.94f);
            fb[i] = damped * g;
            tankPeak = std::max (tankPeak, std::fabs (raw));
        }

        // Orthogonal 4x4 Hadamard mixing matrix (0.5 * H4, spectral norm = 1.0)
        const float m0 = 0.5f * ( fb[0] + fb[1] + fb[2] + fb[3]);
        const float m1 = 0.5f * ( fb[0] - fb[1] + fb[2] - fb[3]);
        const float m2 = 0.5f * ( fb[0] + fb[1] - fb[2] - fb[3]);
        const float m3 = 0.5f * ( fb[0] - fb[1] - fb[2] + fb[3]);

        // Stereo injection preserving stereo image & unity RMS power
        constexpr float kInScale = 0.70710678f;
        writeFdn (0, sanitize (m0 + dL * kInScale));
        writeFdn (1, sanitize (m1 + dR * kInScale));
        writeFdn (2, sanitize (m2 + dL * kInScale));
        writeFdn (3, sanitize (m3 - dR * kInScale));

        // 4. Decorrelated stereo output tap (mono-compatible: L+R = y0+y2, L-R = y1-y3)
        float wetL = 0.5f * (y[0] + y[1] + y[2] - y[3]);
        float wetR = 0.5f * (y[0] - y[1] + y[2] + y[3]);

        // 5. DC Blocker + Panic fade + Musical Return Gain curve + NaN/Inf sanitization
        wetL = sanitize (dcL.process (wetL));
        wetR = sanitize (dcR.process (wetR));

        float gain = std::pow (ret, 1.15f) * 1.45f;
        if (panicFading)
        {
            gain *= panicGain;
            panicGain -= panicStep;
            if (panicGain <= 0.0f)
            {
                clearBuffers();
                tankActive = false;
                silentSamples = 0;
                panicFading = false;
                panicSilenced = true;
                panicGain = 1.0f;
                panicStep = 0.0f;
                outL = 0.0f;
                outR = 0.0f;
                return;
            }
        }

        outL = sanitize (wetL * gain);
        outR = sanitize (wetR * gain);

        // 6. Auto-sleep once tank energy falls cleanly below -100 dBFS for 60 ms
        const float outPeak = std::max (std::fabs (outL), std::fabs (outR));
        if (std::max (tankPeak, outPeak) < 1.0e-5f)
        {
            if (++silentSamples >= sleepThresholdSamples)
            {
                clearBuffers();
                tankActive = false;
                silentSamples = 0;
            }
        }
        else
        {
            silentSamples = 0;
        }
    }

private:
    static constexpr std::size_t kNumLanes    = 4;
    static constexpr std::size_t kApBufSize   = 1024; // > 10.6 ms @ 96 kHz
    static constexpr std::size_t kApBufMask   = kApBufSize - 1;
    static constexpr std::size_t kFdnBufSize  = 8192; // > 85.3 ms @ 96 kHz
    static constexpr std::size_t kFdnBufMask  = kFdnBufSize - 1;

    // Mutually prime-spaced drum room / plate delay times (seconds at Size = 100%)
    static constexpr std::array<float, kNumLanes> kBaseDelaySec {{
        0.02753f, // 27.53 ms
        0.03671f, // 36.71 ms
        0.04783f, // 47.83 ms
        0.05927f  // 59.27 ms
    }};

    static int clampApLen (int n) noexcept
    {
        return std::clamp (n, 8, static_cast<int> (kApBufSize - 2));
    }

    static float onePoleCoeff (float cutoffHz, float fs) noexcept
    {
        const float omega = kTwoPi * clampf (cutoffHz, 200.0f, fs * 0.44f) / fs;
        return clampf (omega / (1.0f + omega), 0.002f, 0.98f);
    }

    void updateDampCoeff (float damp01) noexcept
    {
        lastDamp01 = damp01;
        const float cutoffHz = expRange (1.0f - clampf (damp01, 0.0f, 1.0f), 1600.0f, 14500.0f);
        dampCoeff = onePoleCoeff (cutoffHz, static_cast<float> (sampleRate));
    }

    float processAllpass (int ch, int stage, float x, float g) noexcept
    {
        auto& buf = apBuffers[static_cast<std::size_t> (ch)][static_cast<std::size_t> (stage)];
        auto& w   = apWritePos[static_cast<std::size_t> (ch)][static_cast<std::size_t> (stage)];
        const std::size_t len = static_cast<std::size_t> (apDelayLen[static_cast<std::size_t> (ch)][static_cast<std::size_t> (stage)]);

        const std::size_t r = (w - len) & kApBufMask;
        const float delayed = buf[r];
        const float v = sanitize (x + g * delayed);
        buf[w] = v;
        w = (w + 1u) & kApBufMask;
        return sanitize (delayed - g * v);
    }

    float readFdnLinear (std::size_t lane, float delaySamples) const noexcept
    {
        const auto& buf = fdnBuffers[lane];
        const std::size_t w = fdnWritePos[lane];

        const int dInt = static_cast<int> (delaySamples);
        const float frac = delaySamples - static_cast<float> (dInt);
        const std::size_t i0 = (w - static_cast<std::size_t> (dInt)) & kFdnBufMask;
        const std::size_t i1 = (i0 - 1u) & kFdnBufMask;
        return buf[i0] + frac * (buf[i1] - buf[i0]);
    }

    void writeFdn (std::size_t lane, float sample) noexcept
    {
        auto& w = fdnWritePos[lane];
        fdnBuffers[lane][w] = sample;
        w = (w + 1u) & kFdnBufMask;
    }

    void clearBuffers() noexcept
    {
        for (auto& ch : apBuffers)
            for (auto& st : ch)
                st.fill (0.0f);
        for (auto& ch : apWritePos)
            ch.fill (0u);

        for (auto& lane : fdnBuffers)
            lane.fill (0.0f);
        fdnWritePos.fill (0u);
        dampState.fill (0.0f);

        hpfL.reset();
        hpfR.reset();
        dcL.reset();
        dcR.reset();
    }

    double sampleRate = 44100.0;

    SvfFilter hpfL;
    SvfFilter hpfR;
    DcBlocker dcL;
    DcBlocker dcR;

    SmoothParam sizeSmooth;
    SmoothParam dampSmooth;
    SmoothParam hpfSmooth;
    SmoothParam returnSmooth;

    std::array<std::array<std::array<float, kApBufSize>, 2>, 2> apBuffers {};
    std::array<std::array<std::size_t, 2>, 2> apWritePos {};
    std::array<std::array<int, 2>, 2> apDelayLen {};

    std::array<std::array<float, kFdnBufSize>, kNumLanes> fdnBuffers {};
    std::array<std::size_t, kNumLanes> fdnWritePos {};
    std::array<float, kNumLanes> dampState {};

    float lastHpfHz = -1.0f;
    float lastDamp01 = -1.0f;
    float dampCoeff = 0.5f;
    bool paramsInitialized = false;

    bool tankActive = false;
    int silentSamples = 0;
    int sleepThresholdSamples = 2646;

    bool panicFading = false;
    bool panicSilenced = false;
    float panicGain = 1.0f;
    float panicStep = 0.0f;
    float panicFadeSamples = 132.3f;
};

} // namespace reza::dsp
