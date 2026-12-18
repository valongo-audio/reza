#pragma once

// Hybrid 6/8/12-bit EPROM playback primitive for Reza.
// Pure C++17 DSP depending only on DspPrimitives.h; zero JUCE, zero allocations, zero I/O in audio.
// Architecture matches vintage drum-machine hardware:
//   Static ROM table -> variable-clock ZOH reader (no anti-alias) -> DAC bit quantizer
//   -> pre-VCA envelope reconstruction -> analog VCA -> post-DAC analog filter (HP/LP/Tilt).
// Reusable across the CLUB hats and cymbals and the PCM engine.

#include "../dsp/DspPrimitives.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

/** Immutable PCM ROM descriptor embedded in build/generated/RezaEngineRoms.h. */
struct RomTable
{
    const std::int16_t* data = nullptr; // Quantized signed PCM samples in [-ceil(fullScale), floor(fullScale)]
    std::uint32_t length     = 0u;      // Total sample frames in data
    float sampleRate         = 48000.0f;// Native ROM clock rate (Hz)
    std::uint8_t bitDepth    = 6u;      // Nominal ROM bit depth (6 for CLUB; 8/12 for PCM)
    float fullScale          = 31.0f;   // Divisor mapping data[] into [-1, 1]
    float nominalGain        = 1.0f;    // Gain restoring unit-peak reconstructed waveform
    float envTauSec          = 0.0f;    // > 0 if pre-VCA de-emphasis exp(+t / envTauSec) was applied at encode time
    float envMaxGain         = 1.0f;    // Maximum de-emphasis gain applied at encode time (e.g. 100.0f = +40 dB)
};

/** Variable-clock ZOH ROM reader + DAC quantizer + post-DAC analog VCA/filter chain. */
class RomPlayer
{
public:
    struct PostFilterParams
    {
        float hpHz = 20.0f;
        float hpQ  = 0.707f;
        float lpHz = 20000.0f;
        float lpQ  = 0.707f;
        float tilt = 0.0f; // [-1, 1] TiltFilter amount (0 = exact bypass)
    };

    void prepare (double hostSampleRate) noexcept
    {
        sampleRate = hostSampleRate > 1000.0 ? hostSampleRate : 44100.0;
        invSampleRate = 1.0 / sampleRate;
        hpFilter.prepare (sampleRate);
        lpFilter.prepare (sampleRate);
        tiltFilter.prepare (sampleRate);
        reset();
    }

    void reset() noexcept
    {
        phase = 0.0;
        playing = false;
        envComp = 1.0f;
        minEnvComp = 1.0f;
        envDecayMul = 1.0f;
        lastStep = -1.0;
        hpFilter.reset();
        lpFilter.reset();
        tiltFilter.reset();
        lastHpHz = -1.0f;
        lastHpQ  = -1.0f;
        lastLpHz = -1.0f;
        lastLpQ  = -1.0f;
    }

    void setTable (const RomTable* rom) noexcept
    {
        table = rom;
        if (table == nullptr || table->data == nullptr || table->length == 0u)
            playing = false;
    }

    const RomTable* getTable() const noexcept
    {
        return table;
    }

    /** Starts ROM playback from startOffsetMs (0 = beginning of EPROM). */
    void trigger (float startOffsetMs = 0.0f, bool resetFilters = false) noexcept
    {
        if (table == nullptr || table->data == nullptr || table->length == 0u)
        {
            playing = false;
            return;
        }

        const double startSamples = std::max (0.0, static_cast<double> (startOffsetMs) * 0.001 * static_cast<double> (table->sampleRate));
        if (startSamples >= static_cast<double> (table->length))
        {
            playing = false;
            return;
        }

        phase = startSamples;
        playing = true;
        lastStep = -1.0;

        if (table->envTauSec > 1.0e-5f && table->envMaxGain > 1.0f)
        {
            minEnvComp = 1.0f / table->envMaxGain;
            const float startSec = static_cast<float> (startSamples / static_cast<double> (table->sampleRate));
            envComp = std::max (minEnvComp, std::exp (-startSec / table->envTauSec));
        }
        else
        {
            minEnvComp = 1.0f;
            envComp = 1.0f;
        }

        if (resetFilters)
        {
            hpFilter.reset();
            lpFilter.reset();
            tiltFilter.reset();
        }
    }

    bool isPlaying() const noexcept
    {
        return playing;
    }

    /**
     * Reads one sample through variable-clock ZOH (no anti-aliasing), DAC quantization,
     * and pre-VCA envelope reconstruction. Returns 0.0 once the ROM finishes.
     */
    float nextRaw (float pitchRatio, float dacBits = 6.0f) noexcept
    {
        if (! playing || table == nullptr || table->data == nullptr || table->length == 0u)
            return 0.0f;

        const auto idx = static_cast<std::uint32_t> (phase);
        if (idx >= table->length)
        {
            playing = false;
            return 0.0f;
        }

        const float invScale = (table->fullScale > 0.0f) ? (1.0f / table->fullScale) : (1.0f / 31.0f);
        float s = static_cast<float> (table->data[idx]) * invScale;

        // Additional DAC bit-reduction only if Gear pushes bit depth below the native ROM bit depth.
        const float nativeBits = static_cast<float> (table->bitDepth > 0u ? table->bitDepth : 6u);
        const float safeBits = clampf (dacBits, 2.0f, 16.0f);
        if (safeBits < nativeBits - 0.05f)
        {
            const float halfLevels = std::exp2 (safeBits - 1.0f) - 0.5f;
            s = clampf (std::round (s * halfLevels), -halfLevels, halfLevels) / halfLevels;
        }

        // Apply pre-VCA de-emphasis compensation (reconstructs full-precision tail after 6-bit DAC)
        // plus a short 32-sample linear taper at the very end of the ROM to prevent end-of-table clicks.
        float out = s * envComp * table->nominalGain;
        constexpr std::uint32_t kEndFadeSamples = 32u;
        if (table->length > kEndFadeSamples && idx >= table->length - kEndFadeSamples)
        {
            const float rem = static_cast<float> (table->length - idx) / static_cast<float> (kEndFadeSamples);
            out *= clampf (rem, 0.0f, 1.0f);
        }

        // Advance variable clock phase (pure ZOH step = romSr / hostSr * pitchRatio).
        const float safePitch = clampf (pitchRatio, 0.125f, 8.0f);
        const double step = (static_cast<double> (table->sampleRate) * invSampleRate) * static_cast<double> (safePitch);

        if (table->envTauSec > 1.0e-5f && table->envMaxGain > 1.0f)
        {
            if (std::fabs (step - lastStep) > 1.0e-9)
            {
                lastStep = step;
                const double dtRom = step / static_cast<double> (table->sampleRate);
                envDecayMul = static_cast<float> (std::exp (-dtRom / static_cast<double> (table->envTauSec)));
            }
            envComp = std::max (minEnvComp, envComp * envDecayMul);
        }

        phase += step;
        if (phase >= static_cast<double> (table->length))
            playing = false;

        return sanitize (out);
    }

    /** Analog post-DAC stage: VCA multiplication followed by analog HP/LP/Tilt tone shaping. */
    float processPost (float dacSample, float vcaGain, const PostFilterParams& filt) noexcept
    {
        float sig = dacSample * vcaGain;

        const float maxLp = static_cast<float> (sampleRate) * 0.44f;
        const bool useHp = (filt.hpHz > 25.0f);
        const bool useLp = (filt.lpHz < maxLp);

        if (useHp)
        {
            const float hpHz = clampf (filt.hpHz, 20.0f, maxLp);
            const float hpQ  = clampf (filt.hpQ, 0.35f, 12.0f);
            if (lastHpHz < 0.0f || std::fabs (hpHz - lastHpHz) > lastHpHz * 0.005f || std::fabs (hpQ - lastHpQ) > 0.005f)
            {
                hpFilter.setParams (hpHz, hpQ);
                lastHpHz = hpHz;
                lastHpQ  = hpQ;
            }
            sig = hpFilter.processHP (sig);
        }

        if (useLp)
        {
            const float lpHz = clampf (filt.lpHz, 80.0f, maxLp);
            const float lpQ  = clampf (filt.lpQ, 0.35f, 12.0f);
            if (lastLpHz < 0.0f || std::fabs (lpHz - lastLpHz) > lastLpHz * 0.005f || std::fabs (lpQ - lastLpQ) > 0.005f)
            {
                lpFilter.setParams (lpHz, lpQ);
                lastLpHz = lpHz;
                lastLpQ  = lpQ;
            }
            sig = lpFilter.processLP (sig);
        }

        if (std::fabs (filt.tilt) > 1.0e-4f)
            sig = tiltFilter.process (sig, filt.tilt);

        return sanitize (sig);
    }

private:
    const RomTable* table = nullptr;
    double sampleRate = 48000.0;
    double invSampleRate = 1.0 / 48000.0;
    double phase = 0.0;
    bool playing = false;

    float envComp = 1.0f;
    float minEnvComp = 1.0f;
    float envDecayMul = 1.0f;
    double lastStep = -1.0;

    SvfFilter hpFilter;
    SvfFilter lpFilter;
    TiltFilter tiltFilter;
    float lastHpHz = -1.0f;
    float lastHpQ  = -1.0f;
    float lastLpHz = -1.0f;
    float lastLpQ  = -1.0f;
};

} // namespace reza::dsp
