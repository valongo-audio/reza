#pragma once

// WARM Rimshot engine: woody low sine + triangle ping through normalised band-passes, a short
// square ring and a stick-noise snap. The shape of the hit: a flat top, a ping with its own short envelope, a body that
// comes in after it and a symmetric clipper that gives the body its odd harmonics (each off at 0).
// Constants in library/engines/warm.xml. Pure C++17 DSP; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngine808Data.h"

#include <algorithm>
#include <cmath>

namespace reza::dsp
{

class Rim808
{
public:
    struct TriggerInput
    {
        float decay01;
        float punch01;
        float gearPitchTime;
        float velGain;
        float velBright;
        float velDecScale;
        float mainAttMs;
        float snapAttMs;
        float decayScale;
        float filterScale;
        float pitchRatioVar;
    };

    struct ProcessInput
    {
        float decay01;
        float tone01;
        float punch01;
        float drive01;
        float tuneSt;
    };

    static constexpr float baseFreqHz() noexcept { return kDefaultRim808Data.baseFreqHz; }

    void setData (const Rim808Data* newData) noexcept { engineData = newData != nullptr ? newData : &kDefaultRim808Data; }

    void prepare (double sr) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        osc1.prepare (sampleRate);
        osc2.prepare (sampleRate);
        osc3.prepare (sampleRate);
        mainEnv.prepare (sampleRate);
        pingEnv.prepare (sampleRate);
        samplesPerMs = static_cast<float> (sampleRate * 0.001);
        snapEnv.prepare (sampleRate);
        pitchEnv.prepare (sampleRate);
        bp1.prepare (sampleRate);
        bp2.prepare (sampleRate);
        hpFilter.prepare (sampleRate);
        invSr = static_cast<float> (1.0 / sampleRate);
        primeSamples = static_cast<int> (std::lround (sampleRate * 0.001 * kPrimeMs));
        reset();
    }

    void reset() noexcept
    {
        osc1.reset (0.0f);
        osc2.reset (0.23f);
        osc3.reset (0.47f);
        mainEnv.reset();
        pingEnv.reset();
        snapEnv.reset();
        lowRamp = 1.0f;
        lowRampInc = 0.0f;
        pitchEnv.reset();
        bp1.reset();
        bp2.reset();
        hpFilter.reset();
        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        decayScale = 1.0f;
        filterScale = 1.0f;
        pitchRatioVar = 1.0f;
        primeBody = false;
    }

    void trigger (const TriggerInput& in) noexcept
    {
        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        decayScale = in.decayScale;
        filterScale = in.filterScale;
        pitchRatioVar = in.pitchRatioVar;

        // Free-running oscillators: an analog retrigger never resets their phase. restPhaseReset starts a
        // hit on a silent voice from fixed phases and clean filters, so every hit from rest is the same
        // (0 = free-running from the previous hit, 606). The body band-pass sits before the envelope, so a free-running
        // voice keeps it in steady state between hits; the first process() call primes it the same way (primeBody).
        const auto& d = *engineData;
        if (d.restPhaseReset > 0.0f && ! isActive())
        {
            osc1.reset (d.restPhase[0]);
            osc2.reset (d.restPhase[1]);
            osc3.reset (d.restPhase[2]);
            bp1.reset();
            bp2.reset();
            hpFilter.reset();
            primeBody = true;
        }
        // A hit on a silent voice fades the body in behind the ping; a retrigger leaves a sounding body alone.
        if (d.lowAttackMs > 0.0f && ! mainEnv.isActive())
        {
            lowRamp = 0.0f;
            lowRampInc = 1.0f / (d.lowAttackMs * samplesPerMs);
        }
        mainEnv.trigger (in.mainAttMs, d.holdMs, d.decayMs.eval (in.decay01) * velDecScale * decayScale);
        if (d.pingDecayMs > 0.0f)
            pingEnv.trigger (in.mainAttMs, d.pingHoldMs, d.pingDecayMs);
        snapEnv.trigger (in.snapAttMs, 2.6f + in.punch01 * 4.2f);
        pitchEnv.trigger (0.10f, 5.5f * in.gearPitchTime);
    }

    float process (const ProcessInput& in, NoiseGen& noise) noexcept
    {
        const auto& d = *engineData;
        mainEnv.setDecayTimes (d.decayMs.eval (in.decay01) * velDecScale * decayScale);

        const float env = mainEnv.next();
        const float pingAmp = d.pingDecayMs > 0.0f ? pingEnv.next() : env;
        lowRamp = std::min (1.0f, lowRamp + lowRampInc);
        const float sEnv = snapEnv.next();
        const float pEnv = pitchEnv.next();

        const float tuneRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f)) * pitchRatioVar;
        const float tone = in.tone01;
        const float punch = in.punch01;
        const float bright = clampf (0.56f * tone + 0.44f * velBright, 0.0f, 1.0f);
        const float fScale = filterScale;
        const float velSnap = 0.18f + 0.82f * velBright;
        const float velFlick = 0.28f + 0.72f * velBright;

        // The band-pass outputs are normalised (peak gain 1; SvfFilter's BP peaks at Q) and the 1.7 kHz ping leads.
        // The stick noise and the ping share bp1, so their inputs are added before its one call per sample.
        if (primeBody)
        {
            // kPrimeMs of the body sine (without the flick) run into the band-pass, ending on osc1's phase.
            primeBody = false;
            const float primeHz = d.lowHz * tuneRatio;
            bp2.setParams (primeHz * fScale, d.lowQ);
            PolyBlepOsc primer = osc1;
            primer.reset (osc1.getPhase() - primeHz * invSr * static_cast<float> (primeSamples));
            for (int i = 0; i < primeSamples; ++i)
                bp2.processBP (primer.nextSine (primeHz));
        }
        const float flick = 1.0f + pEnv * (0.07f + 0.14f * punch) * velFlick;
        const float woodLow = osc1.nextSine (d.lowHz * tuneRatio * flick);
        const float woodHi = osc2.nextTriangle (d.highHz * tuneRatio * flick);
        const float rimRing = osc3.nextSquare (d.midHz * tuneRatio) * sEnv * 0.35f * velSnap;

        const float q1 = d.highQ + 1.1f * tone;
        bp1.setParams (d.pingHz.eval (bright) * std::sqrt (tuneRatio) * fScale, q1);
        bp2.setParams (d.lowHz * tuneRatio * fScale, d.lowQ);

        const float snapNoise = noise.nextWhite() * sEnv * (0.28f + 0.44f * punch) * velSnap;
        const float hiPath = bp1.processBP ((woodHi + rimRing) * (0.58f + 0.38f * tone) * pingAmp * 1.18f * d.highGain + snapNoise * d.noiseGain)
                           * (1.0f / q1);
        float body = bp2.processBP (woodLow) * (1.0f / d.lowQ);
        if (d.lowClip > 0.0f)
            body = std::tanh (d.lowClip * body) / std::tanh (d.lowClip); // before the envelope: constant harmonics
        const float lowPath = body * (0.88f - 0.25f * tone) * env * lowRamp * 1.18f * d.lowGain;

        hpFilter.setParams (d.hpHz, 0.72f);
        const float sig = hpFilter.processHP (lowPath + hiPath) * d.level * velGain;
        return voiceSatSym (sig, in.drive01, velBright, d.satWarmth);
    }

    bool isActive() const noexcept
    {
        return mainEnv.isActive() || snapEnv.isActive() || pingEnv.isActive();
    }

private:
    static constexpr double kPrimeMs = 20.0; // > 10 time constants of the body band-pass (Q 2.5 at 457 Hz: 1.7 ms)

    const Rim808Data* engineData = &kDefaultRim808Data;
    PolyBlepOsc osc1;
    PolyBlepOsc osc2;
    PolyBlepOsc osc3;
    HoldDecayEnv mainEnv;
    HoldDecayEnv pingEnv;
    ExpEnv snapEnv;
    ExpEnv pitchEnv;
    SvfFilter bp1;
    SvfFilter bp2;
    SvfFilter hpFilter;

    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float decayScale = 1.0f;
    float filterScale = 1.0f;
    float pitchRatioVar = 1.0f;
    float samplesPerMs = 44.1f;
    float lowRamp = 1.0f;
    float lowRampInc = 0.0f;
    float invSr = 1.0f / 48000.0f;
    int primeSamples = 960;
    bool primeBody = false;
};

} // namespace reza::dsp
