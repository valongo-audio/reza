#pragma once

// Isolated CLUB Snare A/B engine.
// Pure C++17 DSP depending only on DspPrimitives.h, VoiceBase.h and generated engine data; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../../dsp/VoiceBase.h"
#include "../EngineCurve.h"
#include "RezaEngine909Data.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

class Snare909
{
public:
    static constexpr int kNumWireLayers = 4;

    struct SharedWireLayer
    {
        SvfFilter& noiseHp;
        SvfFilter& noiseBp;
        SvfFilter& noiseLp;
        float& lastLpHz;
        float velBright;
        MicroVariation microVar;
    };

    struct TriggerInput
    {
        float decay01;
        float tone01;
        float punch01;
        float tuneSt;
        float gearPitchTime;
        float velAmp;
        float velBright;
        float velDecScale;
        float bodyAttMs;
        float body1DecayMs;
        float noiseAttMs;
        float snapAttMs;
        float velPitchTarget;
        MicroVariation microVar;
        bool  wasBodyActive;
        int   wireIdx;
    };

    struct ProcessInput
    {
        float decay01;
        float tone01;
        float punch01;
        float tuneSt;
        float gearBodyNoise;
        float gearPitchDepth;
        float velDecScale;
        float microDecayScale;
        float microPitchRatio;
    };

    static constexpr float baseFreqHz (bool isSecondary = false) noexcept
    {
        return isSecondary ? kDefaultSnare909Data.baseFreqHzB : kDefaultSnare909Data.baseFreqHzA;
    }

    static float computeBodyDecayMs (float decay01) noexcept
    {
        return kDefaultSnare909Data.bodyDecayMs.eval (decay01);
    }

    static float computeNoiseDecayMs (float decay01) noexcept
    {
        return kDefaultSnare909Data.noiseDecayMs.eval (decay01);
    }

    static constexpr float pitchBendScale (float pitchRatio) noexcept
    {
        return pitchRatio > 1.0f ? (1.0f / pitchRatio) : 1.0f;
    }

    void setSecondary (bool secondary) noexcept
    {
        isSnareB = secondary;
    }

    void setData (const Snare909Data* engineData) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultSnare909Data;
        for (auto& slot : wireSlots)
            slot.airLp.setParams (data->airLpHz, data->airLpQ);
        const float curTone = toneSmooth.value();
        toneSmooth.prepare (sampleRate, data->toneSmoothMs);
        toneSmooth.snap (curTone);
        cachedDecay = -1.0f;
        cachedTone = -1.0f;
        cachedTune = 999.0f;
    }

    const Snare909Data* getData() const noexcept
    {
        return data;
    }

    void prepare (double sr, bool secondary = false, const Snare909Data* engineData = &kDefaultSnare909Data) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultSnare909Data;
        isSnareB = secondary;
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        noiseRateScale = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);

        bodyOsc1.prepare (sampleRate);
        bodyOsc2.prepare (sampleRate);
        bodyEnv1.prepare (sampleRate);
        bodyEnv2.prepare (sampleRate);
        pitchEnv.prepare (sampleRate);
        toneSmooth.prepare (sampleRate, data->toneSmoothMs);

        for (auto& slot : wireSlots)
            slot.prepare (sampleRate, data->airLpHz, data->airLpQ);

        reset();
    }

    void reset() noexcept
    {
        bodyOsc1.reset (0.0f);
        bodyOsc2.reset (data->body2InitPhase);
        bodyEnv1.reset();
        bodyEnv2.reset();
        pitchEnv.reset();
        toneSmooth.snap (0.5f);

        for (auto& slot : wireSlots)
            slot.reset();

        cachedDecay = -1.0f;
        cachedTone = -1.0f;
        cachedTune = 999.0f;
        cachedTune1Ratio = 1.0f;
        cachedTune2Ratio = 1.0f;
        cachedBendScale = 1.0f;
        currentTone = 0.5f;
    }

    void resetWire (std::size_t idx) noexcept
    {
        wireSlots[idx].reset();
    }

    bool isBodyActive() const noexcept
    {
        return bodyEnv1.isActive() || bodyEnv2.isActive();
    }

    float bodyLevel() const noexcept
    {
        return bodyEnv1.current();
    }

    bool isWireActive (std::size_t idx) const noexcept
    {
        return wireSlots[idx].isActive();
    }

    bool isActive() const noexcept
    {
        if (isBodyActive())
            return true;
        for (const auto& slot : wireSlots)
            if (slot.isActive())
                return true;
        return false;
    }

    void trigger (const TriggerInput& in, SharedWireLayer& layer, ExpEnv& snapEnv) noexcept
    {
        const auto& d = *data;
        if (! in.wasBodyActive)
        {
            bodyOsc1.reset (0.0f);
            bodyOsc2.reset (d.body2InitPhase);
        }
        const float bodyHeadroom = in.wasBodyActive ? d.bodyHeadroom : 0.0f;
        const float bodyAttMs = in.bodyAttMs + d.bodyMinAttMs;
        bodyEnv1.recharge (bodyAttMs, in.body1DecayMs, in.velAmp, bodyHeadroom, d.bodyMaxPeak);
        bodyEnv2.recharge (bodyAttMs, in.body1DecayMs * d.body2DecayRatio, in.velAmp, bodyHeadroom, d.bodyMaxPeak);

        const float pitchDecayMs = d.pitchDecayMs.eval (in.punch01) * in.gearPitchTime;
        const float snapDecayMs  = d.snapDecayMs.eval (in.punch01);
        pitchEnv.recharge (d.pitchAttMs, pitchDecayMs, in.velPitchTarget, 0.0f, 1.0f);

        auto& slot = wireSlots[static_cast<std::size_t> (in.wireIdx)];
        slot.peakBp.reset();
        slot.airLp.reset();
        slot.coeffCountdown = 0;
        slot.noiseEnv.reset();
        slot.velDecScale = in.velDecScale;
        slot.microDecayScale = in.microVar.decayScale;

        // CLUB snappy VCA envelope: Tone controls post-attack wire decay (91..468 ms t60_hi).
        const float holdBase = isSnareB ? d.holdBaseB.eval (in.velBright)
                                        : d.holdBaseA.eval (in.velBright);
        const float holdMs = clampf (holdBase * in.microVar.decayScale, d.holdMinMs, d.holdMaxMs);
        const float decScale = d.noiseDecayScale.eval (in.decay01) * d.toneNoiseDecayScale.eval (in.tone01)
                             * in.velDecScale * in.microVar.decayScale;
        slot.noiseEnv.trigger (in.noiseAttMs + d.noiseMinAttMs, holdMs, d.noiseDecay1Ms, d.noiseDecay2Ms,
                               d.noiseKnee, decScale, 1.0f);
        if (! in.wasBodyActive)
            toneSmooth.snap (in.tone01);

        snapEnv.trigger (in.snapAttMs, snapDecayMs);

        cachedDecay = in.decay01;
        cachedTone = in.tone01;
        updateTuneCache (in.tuneSt);
        updateLayerFilters (slot, layer, toneSmooth.value(), 1.0f, 1.0f);
        slot.coeffCountdown = kUpdateInterval;
    }

    float processBody (const ProcessInput& in) noexcept
    {
        const auto& d = *data;
        toneSmooth.setTarget (in.tone01);
        const float sTone = toneSmooth.next();
        currentTone = sTone;

        if (std::fabs (in.decay01 - cachedDecay) > 1.0e-3f || std::fabs (in.tone01 - cachedTone) > 1.0e-3f)
        {
            const float bDec = d.bodyDecayMs.eval (in.decay01) * in.velDecScale * in.microDecayScale;
            bodyEnv1.setDecayMs (bDec);
            bodyEnv2.setDecayMs (bDec * d.body2DecayRatio);
            const float decScaleBase = d.noiseDecayScale.eval (in.decay01) * d.toneNoiseDecayScale.eval (in.tone01);
            for (auto& slot : wireSlots)
            {
                if (slot.noiseEnv.isActive())
                    slot.noiseEnv.setDecayScale (decScaleBase * slot.velDecScale * slot.microDecayScale);
            }
            cachedDecay = in.decay01;
            cachedTone = in.tone01;
        }
        if (std::fabs (in.tuneSt - cachedTune) > 1.0e-3f)
            updateTuneCache (in.tuneSt);

        const float bEnv1 = bodyEnv1.next();
        const float bEnv2 = bodyEnv2.next();
        const float pEnv  = pitchEnv.next();

        const float baseHz = (isSnareB ? d.baseFreqHzB : d.baseFreqHzA) * in.microPitchRatio;
        const float gearBodyScale = clampf (1.0f - 0.50f * in.gearBodyNoise, 0.30f, 1.50f);
        const float bodyMix = d.bodyMix.eval (sTone) * gearBodyScale;
        const float pDepth = in.gearPitchDepth * cachedBendScale;

        // CLUB dual bridged-T bodies (~148 + ~181.5 Hz for Snare A) with light Q40 coupling.
        const float pEnvCurve = pEnv * (d.pitchCurveLin + d.pitchCurveQuad * pEnv);
        const float f1 = baseHz * d.body1Ratio * cachedTune1Ratio * (1.0f + d.body1PitchDepth.eval (in.punch01) * pDepth * pEnvCurve);
        const float f2Base = baseHz * d.body2Ratio * cachedTune2Ratio * (1.0f + d.body2PitchDepth.eval (in.punch01) * pDepth * pEnv);
        const float raw1 = bodyOsc1.nextSine (f1);
        const float q40Cond = std::max (0.0f, raw1 - d.q40Threshold);
        const float p2 = bodyOsc2.getPhase();
        const float f2Coupled = std::max (d.q40MinFreqHz, f2Base * (1.0f - d.q40CouplingDepth * q40Cond * std::sin (kTwoPi * p2)));
        const float raw2 = bodyOsc2.nextSine (f2Coupled);
        const float q40Product = (q40Cond * raw2) * d.q40ProductGain;

        // The bridged-T bodies are not pure sines: the body keeps a 2nd harmonic ~16 dB under the body and adds
        // much more 300-1000 Hz energy in the first ~15 ms (short t60_lo). Chebyshev identities on each sine
        // (cos 2θ = 1 - 2 sin²θ, sin 3θ = 3 sinθ - 4 sin³θ) give the harmonics without extra oscillators; the
        // pitch envelope carries the attack boost.
        const float harmScale = 1.0f + d.bodyHarmTrans * pEnv;
        const float hb1 = d.bodyHarm2 * (1.0f - 2.0f * raw1 * raw1) + d.bodyHarm3 * raw1 * (3.0f - 4.0f * raw1 * raw1);
        const float hb2 = d.bodyHarm2 * (1.0f - 2.0f * raw2 * raw2) + d.bodyHarm3 * raw2 * (3.0f - 4.0f * raw2 * raw2);
        const float harm = harmScale * (hb1 * d.body1Gain * bEnv1 + hb2 * d.body2Gain * bEnv2);

        return (raw1 * d.body1Gain * bEnv1 + raw2 * d.body2Gain * bEnv2 + q40Product * bEnv2 + harm) * bodyMix;
    }

    float processWireLayer (std::size_t idx, SharedWireLayer& layer, float sEnv, float white,
                            float punch01, float gearNoiseScale) noexcept
    {
        const auto& d = *data;
        auto& slot = wireSlots[idx];
        const float nEnv = slot.noiseEnv.next();

        const float velSnappyScale = d.velSnappyBase + d.velSnappyVel * layer.velBright;
        const float snappyMix = d.snappyMix.eval (punch01) * velSnappyScale * gearNoiseScale;
        const float snapAmt   = d.snapAmt.eval (punch01) * (d.snapVelBase + d.snapVelVel * layer.velBright * layer.velBright) * gearNoiseScale;

        if (slot.coeffCountdown <= 0)
        {
            updateLayerFilters (slot, layer, currentTone, nEnv, sEnv);
            slot.coeffCountdown = kUpdateInterval;
        }
        --slot.coeffCountdown;

        const float wnScaled = slot.airLp.processLP (white * noiseRateScale);
        const float hpN = layer.noiseHp.processHP (wnScaled);
        const float bpN = layer.noiseBp.processBP (wnScaled);
        const float pk8k = slot.peakBp.processBP (wnScaled);
        const float wireNoise = layer.noiseLp.processLP (hpN * d.wireHpMix + bpN * d.wireBpMix + pk8k * d.wirePeakMix);
        const float snappy = wireNoise * nEnv * snappyMix * d.snappyOutGain;
        const float stickSnap = (hpN * d.snapHpMix + bpN * d.snapBpMix + pk8k * d.snapPeakMix) * sEnv * snapAmt * d.snapOutGain;
        return snappy + stickSnap;
    }

    float saturate (float sample, float drive01, float velBright) const noexcept
    {
        return voiceSatAsym (sample * data->outGain, drive01, velBright, data->satBaseWarmth);
    }

private:
    static constexpr int kUpdateInterval = 32;

    struct WireSlot
    {
        HoldDecayEnv noiseEnv;
        SvfFilter peakBp;
        SvfFilter airLp;
        int coeffCountdown = 0;
        float velDecScale = 1.0f;
        float microDecayScale = 1.0f;

        void prepare (double sr, float airLpHz, float airLpQ) noexcept
        {
            noiseEnv.prepare (sr);
            peakBp.prepare (sr);
            airLp.prepare (sr);
            airLp.setParams (airLpHz, airLpQ);
        }

        void reset() noexcept
        {
            noiseEnv.reset();
            peakBp.reset();
            airLp.reset();
            coeffCountdown = 0;
            velDecScale = 1.0f;
            microDecayScale = 1.0f;
        }

        bool isActive() const noexcept
        {
            return noiseEnv.isActive();
        }
    };

    void updateTuneCache (float tuneSt) noexcept
    {
        cachedTune = tuneSt;
        const float clamped = clampf (tuneSt, -12.0f, 12.0f);
        const float tune01 = (clamped + 12.0f) * (1.0f / 24.0f);
        const float excessSt = clampf (tuneSt - clamped, -12.0f, 12.0f);
        const float excessRatio = (excessSt != 0.0f) ? semitonesToRatio (excessSt) : 1.0f;
        cachedTune1Ratio = data->body1TuneRatio.eval (tune01) * excessRatio;
        cachedTune2Ratio = data->body2TuneRatio.eval (tune01) * excessRatio;
        cachedBendScale = pitchBendScale (cachedTune1Ratio);
    }

    void updateLayerFilters (WireSlot& slot, SharedWireLayer& layer, float tone, float nEnv, float sEnv) noexcept
    {
        const auto& d = *data;
        const float velCutScale = (d.velCutBase + d.velCutVel * layer.velBright) * layer.microVar.filterScale;
        const float fScale = layer.microVar.filterScale;
        layer.noiseHp.setParams (d.wireHpHz.eval (tone) * fScale, d.wireHpQ);
        layer.noiseBp.setParams (d.wireBpHz.eval (tone) * velCutScale, d.wireBpQ);
        slot.peakBp.setParams (clampf (d.peakBpHz.eval (tone) * fScale, d.peakBpMinHz, d.peakBpMaxHz), d.peakBpQ);
        const float baseLp = clampf (d.wireLpHz.eval (tone) * velCutScale, d.wireLpMinBaseHz, d.airLpHz);
        const float damp = d.dampBase + d.dampEnv * clampf (std::max (nEnv, sEnv), 0.0f, 1.0f);
        const float dynLpHz = clampf (baseLp * damp, d.wireLpMinDynHz, d.airLpHz);
        layer.noiseLp.setParams (dynLpHz, d.wireLpQ);
        layer.lastLpHz = dynLpHz;
    }

    const Snare909Data* data = &kDefaultSnare909Data;
    bool isSnareB = false;
    double sampleRate = 44100.0;
    float noiseRateScale = 1.0f;

    PolyBlepOsc bodyOsc1;
    PolyBlepOsc bodyOsc2;
    ExpEnv bodyEnv1;
    ExpEnv bodyEnv2;
    ExpEnv pitchEnv;
    SmoothParam toneSmooth;
    std::array<WireSlot, kNumWireLayers> wireSlots {};

    float cachedDecay = -1.0f;
    float cachedTone = -1.0f;
    float cachedTune = 999.0f;
    float cachedTune1Ratio = 1.0f;
    float cachedTune2Ratio = 1.0f;
    float cachedBendScale = 1.0f;
    float currentTone = 0.5f;
};

} // namespace reza::dsp
