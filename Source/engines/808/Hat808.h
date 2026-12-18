#pragma once

// WARM Closed / Open Hat engine: measured 6-oscillator square bank (duty 0.46), band-pass,
// asymmetric half-wave transistor VCA and an Open Hat hold + two-slope decay. Constants in library/engines/warm.xml. Pure C++17 DSP; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngine808Data.h"

#include <algorithm>
#include <cmath>

namespace reza::dsp
{

class Hat808
{
public:
    struct TriggerInput
    {
        float decay01;
        float tone01;
        float punch01;
        float velGain;
        float velBright;
        float velDecScale;
        float attMs;     // the voice's velocity-softened attack + (1 - Punch) * 0.4 ms
        float clickAttMs;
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

    explicit Hat808 (bool open = false) noexcept : openHat (open) {}

    void setOpen (bool open) noexcept { openHat = open; }

    static constexpr float baseFreqHz() noexcept { return kDefaultHat808Data.baseFreqHz; }

    void setData (const Hat808Data* engineData) noexcept { d = engineData != nullptr ? engineData : &kDefaultHat808Data; }

    void prepare (double sr) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        metal.prepare (sampleRate);
        ampEnv.prepare (sampleRate);
        openEnv.prepare (sampleRate);
        clickEnv.prepare (sampleRate);
        modEnv.prepare (sampleRate);
        toneSmooth.prepare (sampleRate, d->toneSmoothMs);
        bpFilter.prepare (sampleRate);
        hpFilter.prepare (sampleRate);
        clickFilter.prepare (sampleRate);
        tailLp.prepare (sampleRate);
        airLp.prepare (sampleRate);
        airLp.setParams (d->airLpHz, 0.707f);
        noiseSrScale = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);
        maxLpHz = 0.45f * static_cast<float> (sampleRate);
        srComp = std::pow (48000.0f / static_cast<float> (sampleRate), 0.16f);
        reset();
    }

    void reset() noexcept
    {
        metal.reset (true);
        ampEnv.reset();
        openEnv.reset();
        clickEnv.reset();
        modEnv.reset();
        toneSmooth.snap (0.5f);
        bpFilter.reset();
        hpFilter.reset();
        clickFilter.reset();
        tailLp.reset();
        airLp.reset();
        coeffCountdown = 0;
        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        decayScale = 1.0f;
        filterScale = 1.0f;
        pitchRatioVar = 1.0f;
    }

    void trigger (const TriggerInput& in) noexcept
    {
        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        decayScale = in.decayScale;
        filterScale = in.filterScale;
        pitchRatioVar = in.pitchRatioVar;

        tailLp.reset();
        const float decMs = computeDecayMs (in.decay01) * velDecScale * decayScale;
        const float attMs = in.attMs;
        const float clkAttMs = in.clickAttMs;

        openEnv.reset();
        airLp.reset();
        airLp.setParams (std::min (d->airLpHz * (openHat ? 1.0f : d->closedLpScale), maxLpHz), 0.707f);
        coeffCountdown = 0;
        toneSmooth.snap (in.tone01);
        if (openHat)
        {
            ampEnv.reset();
            // WARM Open Hat hold plateau + two-slope decay; Decay stretches the post-hold slopes only.
            const float holdMs = clampf ((d->openHoldMs + d->openHoldVelMs * velBright) * decayScale, 60.0f, 115.0f);
            openEnv.trigger (attMs, holdMs, d->openDecay1Ms, d->openDecay2Ms, d->openKnee, decMs / openRefDecayMs(), 1.0f);
        }
        else
        {
            ampEnv.trigger (attMs, decMs);
        }
        clickEnv.trigger (clkAttMs, (1.8f + in.punch01 * 3.0f) * (0.55f + 0.45f * velBright));
        modEnv.trigger (0.5f, openHat ? decMs * 0.60f : 22.0f);
    }

    float process (const ProcessInput& in, NoiseGen& noise) noexcept
    {
        const float decMs = computeDecayMs (in.decay01) * velDecScale * decayScale;
        float env = 0.0f;
        if (openHat)
        {
            openEnv.setDecayScale (decMs / openRefDecayMs());
            env = openEnv.next();
        }
        else
        {
            ampEnv.setDecayMs (decMs);
            env = ampEnv.next();
        }
        const float clkEnv = clickEnv.next();
        const float mEnv = modEnv.next();

        const float tuneRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f));
        const float pitchScale = tuneRatio * pitchRatioVar;
        const float fScale = filterScale;
        const float velClk = 0.18f + 0.82f * velBright;
        const float velAir = 0.36f + 0.64f * velBright;
        const float wn = noise.nextWhite();

        toneSmooth.setTarget (in.tone01);
        const float smoothBright = brightness (toneSmooth.next());
        if (coeffCountdown <= 0)
        {
            const float modHz = openHat ? (mEnv * d->openModHz) : 0.0f;
            // openFilterScale moves the Open Hat's band apart from the Closed Hat's (808: 1).
            const float bandScale = openHat ? fScale * d->openFilterScale : fScale;
            // tuneFilterTrack: the band-pass and the high-pass follow Tune, so raising Tune brightens the hat
            // (0 leaves the coefficients untouched). Tune 0 gives a ratio of exactly 1.
            if (d->tuneFilterTrack > 0.0f)
            {
                const float track = std::pow (tuneRatio, d->tuneFilterTrack);
                bpFilter.setParams (std::min ((d->bpHz.eval (smoothBright) + modHz) * bandScale * track, maxLpHz), d->bpQ);
                hpFilter.setParams (std::min (d->hpHz.eval (smoothBright) * bandScale * track, maxLpHz), 0.80f);
            }
            else
            {
                bpFilter.setParams ((d->bpHz.eval (smoothBright) + modHz) * bandScale, d->bpQ);
                hpFilter.setParams (d->hpHz.eval (smoothBright) * bandScale, 0.80f);
            }
            clickFilter.setParams (d->clickHz * bandScale, 1.10f);
            const float tailDamp = openHat ? (0.42f + 0.58f * std::sqrt (clampf (env, 0.0f, 1.0f)))
                                           : (0.46f + 0.54f * std::sqrt (clampf (env, 0.0f, 1.0f)));
            // The Closed Hat opens its output low-pass further than the Open Hat (closedLpScale).
            const float lpScale = openHat ? 1.0f : d->closedLpScale;
            const float tailLpHz = clampf (d->tailLpHz.eval (smoothBright) * tailDamp * fScale * lpScale, 3200.0f,
                                           std::min (d->airLpHz * lpScale, maxLpHz));
            tailLp.setParams (tailLpHz, 0.707f);
            coeffCountdown = kCoeffUpdateInterval;
        }
        --coeffCountdown;

        // Measured WARM 6-oscillator frequencies (Schmitt-trigger duty) + subtle sqrt(fs/48000) IM noise
        // + asymmetric half-wave transistor VCA.
        const float m = metal.nextWithDuty (MetallicBank6::kFreqs808Measured, pitchScale, d->duty) * srComp;
        const float wnLim = airLp.processLP (wn * noiseSrScale);
        const float noiseScale = openHat ? 1.0f : d->closedNoiseScale;
        const float imSrc = m + wnLim * (0.14f + 0.08f * smoothBright) * velAir * noiseScale;
        const float preVca = bpFilter.processBP (imSrc) * 1.48f + imSrc * 0.22f;
        const float rect = 0.5f * (preVca + std::sqrt (preVca * preVca + 0.0036f) - 0.06f);
        const float vcaOut = (rect * 0.74f + preVca * 0.26f) * env;
        float hpOut = hpFilter.processHP (vcaOut);
        // hpLeak: part of the VCA output skips the high-pass, a broadband floor under the metal (808: 0).
        if (d->hpLeak > 0.0f)
            hpOut += d->hpLeak * vcaOut;
        const float body = tailLp.processLP (hpOut);
        const float clk = clickFilter.processBP (wnLim) * clkEnv * (0.16f + 0.44f * in.punch01) * velClk;
        float sig = openHat ? (body * 1.09f + clk * 0.96f) * d->openLevel * velGain
                            : (body * 1.52f + clk * 1.15f) * d->closedLevel * velGain;
        if (in.drive01 > 1.0e-4f)
            sig = voiceSatSym (sig, in.drive01, velBright, 0.0f);
        return sig;
    }

    bool isActive() const noexcept
    {
        return ampEnv.isActive() || openEnv.isActive() || clickEnv.isActive();
    }

private:
    static constexpr int kCoeffUpdateInterval = 32;

    float brightness (float tone01) const noexcept
    {
        return clampf (0.54f * clampf (tone01, 0.0f, 1.0f) + 0.46f * velBright, 0.0f, 1.0f);
    }

    float computeDecayMs (float decay01) const noexcept
    {
        return openHat ? d->openDecayMs.eval (decay01) : d->closedDecayMs.eval (decay01);
    }

    /** The open hat's post-hold slopes are written for Decay 50 %. */
    float openRefDecayMs() const noexcept { return d->openDecayMs.eval (0.5f); }

    const Hat808Data* d = &kDefaultHat808Data;
    bool openHat = false;

    MetallicBank6 metal;
    ExpEnv ampEnv;
    HoldDecayEnv openEnv;
    ExpEnv clickEnv;
    ExpEnv modEnv;
    SmoothParam toneSmooth;
    SvfFilter bpFilter;
    SvfFilter hpFilter;
    SvfFilter clickFilter;
    SvfFilter tailLp;
    SvfFilter airLp;
    float noiseSrScale = 1.0f;
    float maxLpHz = 19845.0f;
    float srComp = 1.0f;
    int coeffCountdown = 0;

    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float decayScale = 1.0f;
    float filterScale = 1.0f;
    float pitchRatioVar = 1.0f;
};

} // namespace reza::dsp
