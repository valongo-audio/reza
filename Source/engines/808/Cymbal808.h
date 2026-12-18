#pragma once

// WARM Crash / Ride engine: 6-oscillator square bank through two band-passes with
// frequency-dependent decay, a noise splash (Crash) or a two-oscillator bell ping (Ride). Constants in library/engines/warm.xml.
// The WARM engine has a single cymbal; the Ride is invented in its style. Pure C++17 DSP; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngine808Data.h"

#include <algorithm>
#include <cmath>

namespace reza::dsp
{

class Cymbal808
{
public:
    struct TriggerInput
    {
        float decay01;
        float punch01;
        float velGain;
        float velBright;
        float velDecScale;
        float decayScale;
        float filterScale;
        float pitchRatioVar;
        float phaseOffset;
    };

    struct ProcessInput
    {
        float decay01;
        float tone01;
        float punch01;
        float drive01;
        float tuneSt;
    };

    explicit Cymbal808 (bool ride = false) noexcept : rideMode (ride) {}

    void setRide (bool ride) noexcept { rideMode = ride; }

    /** One table for this instance, crash or ride according to its mode; nullptr restores the compiled one. */
    void setData (const Cymbal808Data* newData) noexcept { customData = newData; }

    static constexpr float baseFreqHz (bool isRide = false) noexcept
    {
        return isRide ? kDefaultRide808Data.baseFreqHz : kDefaultCrash808Data.baseFreqHz;
    }

    void prepare (double sr) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        metal.prepare (sampleRate);
        pingOsc1.prepare (sampleRate);
        pingOsc2.prepare (sampleRate);
        tailEnv.prepare (sampleRate);
        midEnv.prepare (sampleRate);
        pingEnv.prepare (sampleRate);
        bpLow.prepare (sampleRate);
        bpHigh.prepare (sampleRate);
        hpOut.prepare (sampleRate);
        airFilter.prepare (sampleRate);
        airLp.prepare (sampleRate);
        airLp.setParams (data().airLpHz, 0.707f);
        tailLp.prepare (sampleRate);
        noiseSrScale = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);
        srHz = static_cast<float> (sampleRate);
        maxFilterHz = 0.45f * srHz;
        reset();
    }

    void reset() noexcept
    {
        metal.reset (true);
        pingOsc1.reset (0.0f);
        pingOsc2.reset (0.31f);
        tailEnv.reset();
        midEnv.reset();
        pingEnv.reset();
        bpLow.reset();
        bpHigh.reset();
        hpOut.reset();
        airFilter.reset();
        airLp.reset();
        tailLp.reset();
        coeffCountdown = 0;
        lowSwell = 1.0f;
        lowSwellInc = 1.0f;
        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        decayScale = 1.0f;
        filterScale = 1.0f;
        pitchRatioVar = 1.0f;
    }

    void trigger (const TriggerInput& in) noexcept
    {
        const auto& d = data();
        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        decayScale = in.decayScale;
        filterScale = in.filterScale;
        pitchRatioVar = in.pitchRatioVar;

        pingOsc1.reset (0.0f);
        pingOsc2.reset (0.31f + in.phaseOffset);

        const float tailMs = d.decayMs.eval (in.decay01) * velDecScale * decayScale;
        const float punch = in.punch01;
        if (rideMode)
        {
            // Ride: fast stick ping, articulated bell ring, controlled metallic wash.
            const float attMs = 0.25f + (1.0f - punch) * 0.70f;
            tailEnv.trigger (attMs, tailMs);
            midEnv.trigger (0.20f, tailMs * d.midDecayRatio);
            pingEnv.trigger (0.12f, 28.0f + punch * 48.0f);
        }
        else
        {
            // Crash: explosive splash burst + wide shimmering wash.
            const float attMs = 0.35f + (1.0f - punch) * 1.30f;
            tailEnv.trigger (attMs, tailMs);
            midEnv.trigger (attMs * 0.65f, tailMs * d.midDecayRatio);
            pingEnv.trigger (0.15f, 14.0f + punch * 22.0f);
        }

        airLp.setParams (d.airLpHz, 0.707f);
        airLp.reset();
        tailLp.reset();
        coeffCountdown = 0;
        // Linear swell of the low (tail) band: in the WARM it grows while the bright attack dies.
        if (d.lowAttackMs > 0.0f)
        {
            lowSwell = 0.0f;
            lowSwellInc = 1.0f / std::max (1.0f, d.lowAttackMs * 0.001f * srHz);
        }
        else
        {
            lowSwell = 1.0f;
            lowSwellInc = 1.0f;
        }
    }

    float process (const ProcessInput& in, NoiseGen& noise) noexcept
    {
        const auto& d = data();
        const float tailMs = d.decayMs.eval (in.decay01) * velDecScale * decayScale;
        tailEnv.setDecayMs (tailMs);
        midEnv.setDecayMs (tailMs * d.midDecayRatio);

        const float tEnv = tailEnv.next();
        const float mEnv = midEnv.next();
        const float pEnv = pingEnv.next();

        const float tuneRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f));
        const float pitchScale = tuneRatio * pitchRatioVar;
        const float punch = in.punch01;
        const float bright = clampf (0.68f * in.tone01 + 0.32f * velBright, 0.0f, 1.0f);
        const float fScale = filterScale;
        const float wn = noise.nextWhite();

        if (coeffCountdown <= 0)
        {
            // tuneFilterTrack: both metal bands and the output high-pass follow Tune, so raising Tune brightens the
            // cymbal (0 leaves the coefficients untouched). Tune 0 gives a ratio of exactly 1.
            if (d.tuneFilterTrack > 0.0f)
            {
                const float track = std::pow (tuneRatio, d.tuneFilterTrack);
                bpLow.setParams (std::min (d.bpLowHz.eval (bright) * fScale * track, maxFilterHz), d.bpLowQ);
                bpHigh.setParams (std::min (d.bpHighHz.eval (bright) * fScale * track, maxFilterHz), d.bpHighQ);
                hpOut.setParams (std::min (d.hpOutHz.eval (bright) * fScale * track, maxFilterHz), d.hpOutQ);
            }
            else
            {
                bpLow.setParams (d.bpLowHz.eval (bright) * fScale, d.bpLowQ);
                bpHigh.setParams (d.bpHighHz.eval (bright) * fScale, d.bpHighQ);
                hpOut.setParams (d.hpOutHz.eval (bright) * fScale, d.hpOutQ);
            }
            airFilter.setParams (d.airFilterHz.eval (bright) * fScale, d.airFilterQ);
            // tailDampFloor/Depth: how far the tail low-pass closes as the tail falls (808: 0.24/0.76).
            const float tailDamp = d.tailDampFloor + d.tailDampDepth * std::sqrt (clampf (tEnv, 0.0f, 1.0f));
            const float tailLpHz = clampf (d.tailLpHz.eval (bright) * tailDamp * fScale, 2800.0f, d.airLpHz);
            tailLp.setParams (tailLpHz, 0.707f);
            coeffCountdown = kCoeffUpdateInterval;
        }
        --coeffCountdown;

        const float mRaw = metal.next (MetallicBank6::kFreqs808, pitchScale * d.metalPitch);
        const float m = metallicIntermod (mRaw, 1.75f, 0.60f) * 1.75f;
        const float swell = lowSwell;
        lowSwell = std::min (1.0f, lowSwell + lowSwellInc);
        const float wnLim = airLp.processLP (wn * noiseSrScale);

        float sig = 0.0f;
        if (rideMode)
        {
            const float bell = (pingOsc1.nextSine (d.bellHz1 * pitchScale) * 0.65f
                              + pingOsc2.nextTriangle (d.bellHz2 * pitchScale) * 0.35f)
                             * pEnv * (0.28f + 0.48f * punch);
            // Frequency-dependent decay: the mid wash sustains on tEnv, the upper band decays faster on mEnv.
            const float lowBand = bpLow.processBP (m) * tEnv * d.lowBandLevel;
            const float hiBand = bpHigh.processBP (m) * mEnv * d.highBandLevel;
            const float stick = airFilter.processBP (wnLim) * pEnv * (0.24f + 0.36f * punch);
            const float wash = tailLp.processLP (lowBand + hiBand + stick);
            sig = hpOut.processHP (wash + bell) * d.level;
        }
        else
        {
            // Frequency-dependent decay: the mid shimmer sustains on tEnv; the high band and splash decay faster.
            const float lowBand = bpLow.processBP (m) * tEnv * swell * d.lowBandLevel;
            const float hiBand = bpHigh.processBP (m) * mEnv * d.highBandLevel;
            const float splash = airFilter.processHP (wnLim) * (0.42f * mEnv + 0.03f * tEnv);
            const float wash = std::tanh (tailLp.processLP (lowBand + hiBand + splash) * 1.65f) * (1.0f / 1.65f);
            sig = hpOut.processHP (wash) * d.level;
        }
        if (in.drive01 > 1.0e-4f)
            sig = softClipSym (sig, in.drive01 * 0.80f);
        return sig * velGain;
    }

    bool isActive() const noexcept
    {
        return tailEnv.isActive() || midEnv.isActive() || pingEnv.isActive();
    }

private:
    static constexpr int kCoeffUpdateInterval = 32;

    static float metallicIntermod (float x, float k, float c) noexcept
    {
        return std::tanh (x * k) - x * c;
    }

    const Cymbal808Data& data() const noexcept
    {
        if (customData != nullptr)
            return *customData;
        return rideMode ? kDefaultRide808Data : kDefaultCrash808Data;
    }

    const Cymbal808Data* customData = nullptr;

    bool rideMode = false;

    MetallicBank6 metal;
    PolyBlepOsc pingOsc1;
    PolyBlepOsc pingOsc2;
    ExpEnv tailEnv;
    ExpEnv midEnv;
    ExpEnv pingEnv;
    SvfFilter bpLow;
    SvfFilter bpHigh;
    SvfFilter hpOut;
    SvfFilter airFilter;
    SvfFilter airLp;
    SvfFilter tailLp;
    float noiseSrScale = 1.0f;
    float srHz = 44100.0f;
    float maxFilterHz = 19845.0f;
    float lowSwell = 1.0f;
    float lowSwellInc = 1.0f;
    int coeffCountdown = 0;

    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float decayScale = 1.0f;
    float filterScale = 1.0f;
    float pitchRatioVar = 1.0f;
};

} // namespace reza::dsp
