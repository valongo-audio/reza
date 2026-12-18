#pragma once

// WARM Snare A/B engine: two bridged-T bodies + three upper shell modes and half-wave rectified
// snappy noise (wireClip softens its crest).
// The voice owns the 4 polyphonic wire layers (allocation, ducking, steal fade) and passes the shared filters by
// reference; this class keeps the per-layer state that only the WARM engine needs. Constants in library/engines/warm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../../dsp/ModalDrumHead.h"
#include "../EngineCurve.h"
#include "RezaEngine808Data.h"

#include <array>
#include <cmath>
#include <cstddef>

namespace reza::dsp
{

class Snare808
{
public:
    static constexpr int kNumWireLayers = 4;

    struct SharedWireLayer
    {
        SvfFilter& noiseHp;
        SvfFilter& noiseLp;
        float& lastLpHz;
        float velBright;
        float filterScale;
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
        float decayScale;
        bool  wasBodyActive;
        int   wireIdx;
    };

    struct BodyInput
    {
        float decay01;
        float tone01;
        float punch01;
        float tuneSt;
        float gearBodyNoise;
        float gearPitchDepth;
        float velDecScale;
        float decayScale;
        float pitchRatioVar;
    };

    static constexpr float baseFreqHz (bool isSecondary = false) noexcept
    {
        return isSecondary ? kDefaultSnare808Data.baseFreqHzB : kDefaultSnare808Data.baseFreqHzA;
    }

    float computeBodyDecayMs (float decay01) const noexcept { return d->bodyDecayMs.eval (decay01); }

    void setData (const Snare808Data* engineData) noexcept { d = engineData != nullptr ? engineData : &kDefaultSnare808Data; }

    void prepare (double sr, bool secondary) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        isSnareB = secondary;
        samplesPerMs = static_cast<float> (sampleRate) * 0.001f;
        noiseGain = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);

        bodyOsc1.prepare (sampleRate);
        bodyOsc2.prepare (sampleRate);
        bodyEnv1.prepare (sampleRate);
        bodyEnv2.prepare (sampleRate);
        pitchEnv.prepare (sampleRate);
        modes.prepare (sampleRate, d->modePhaseStep);
        toneSmooth.prepare (sampleRate, d->toneSmoothMs);
        for (auto& w : wires)
        {
            w.noiseEnv.prepare (sampleRate);
            w.preLp.prepare (sampleRate);
            w.rectHp.prepare (sampleRate);
        }
        reset();
    }

    void reset() noexcept
    {
        bodyOsc1.reset (0.0f);
        bodyOsc2.reset (0.15f);
        bodyEnv1.reset();
        bodyEnv2.reset();
        pitchEnv.reset();
        modes.reset();
        toneSmooth.snap (0.5f);
        for (std::size_t i = 0; i < wires.size(); ++i)
            resetWire (i);
        curTone = 0.5f;
        cachedDecay = -1.0f;
        cachedTune = 999.0f;
        cachedPitchRatio = 1.0f;
        cachedBendScale = 1.0f;
    }

    void resetWire (std::size_t idx) noexcept
    {
        auto& w = wires[idx];
        w.noiseEnv.reset();
        w.preLp.reset();
        w.rectHp.reset();
        w.coeffCountdown = 0;
        w.holdLeft = 0;
        w.velDecScale = 1.0f;
        w.decayScale = 1.0f;
    }

    bool isBodyActive() const noexcept { return bodyEnv1.isActive() || bodyEnv2.isActive() || modes.isActive(); }
    float bodyLevel() const noexcept { return bodyEnv1.current(); }
    bool isWireActive (std::size_t idx) const noexcept { return wires[idx].noiseEnv.isActive(); }
    bool isActive() const noexcept
    {
        if (isBodyActive())
            return true;
        for (std::size_t i = 0; i < wires.size(); ++i)
            if (isWireActive (i))
                return true;
        return false;
    }

    void trigger (const TriggerInput& in, const SharedWireLayer& layer, ExpEnv& snapEnv) noexcept
    {
        const float bodyHeadroom = in.wasBodyActive ? 0.12f : 0.0f;
        bodyEnv1.recharge (in.bodyAttMs, in.body1DecayMs, in.velAmp, bodyHeadroom, 1.14f);
        bodyEnv2.recharge (in.bodyAttMs, in.body1DecayMs * d->body2DecayRatio, in.velAmp, bodyHeadroom, 1.14f);
        const float modeVel = 0.42f + 0.58f * in.velBright;
        const float bScale = isSnareB ? d->modeDecayScaleB : 1.0f;
        for (int m = 0; m < kNumModes; ++m)
        {
            const auto u = static_cast<std::size_t> (m);
            modes.strike (m, in.bodyAttMs, in.body1DecayMs * d->modeDecay[u] * bScale,
                          in.velAmp, d->modeWeight[u] * modeVel, bodyHeadroom * 0.5f);
        }
        if (! in.wasBodyActive)
            toneSmooth.snap (in.tone01);
        pitchEnv.recharge (0.20f, d->pitchDecayMs * in.gearPitchTime, in.velPitchTarget, 0.0f, 1.0f);

        const auto wi = static_cast<std::size_t> (in.wireIdx);
        resetWire (wi);
        auto& w = wires[wi];
        w.velDecScale = in.velDecScale;
        w.decayScale = in.decayScale;
        w.noiseEnv.trigger (in.noiseAttMs, d->noiseDecayMs.eval (in.decay01) * in.velDecScale * in.decayScale);
        w.holdLeft = static_cast<int> (d->noiseHoldMs.eval (in.decay01) * in.velDecScale * in.decayScale * samplesPerMs);
        snapEnv.trigger (in.snapAttMs, d->snapDecayMs.eval (in.punch01));

        cachedDecay = in.decay01;
        cachedTune = in.tuneSt;
        cachedPitchRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f));
        cachedBendScale = pitchBendScale (cachedPitchRatio);
        updateLayerFilters (w, layer, toneSmooth.value(), 1.0f, 1.0f);
        w.coeffCountdown = kUpdateInterval;
    }

    /** Next body sample; also tracks Decay/Tune and the smoothed Tone the wire layers read afterwards. */
    float processBody (const BodyInput& in) noexcept
    {
        toneSmooth.setTarget (in.tone01);
        curTone = toneSmooth.next();
        if (std::fabs (in.decay01 - cachedDecay) > 1.0e-3f)
        {
            const float bDec = d->bodyDecayMs.eval (in.decay01) * in.velDecScale * in.decayScale;
            bodyEnv1.setDecayMs (bDec);
            bodyEnv2.setDecayMs (bDec * d->body2DecayRatio);
            const float bScale = isSnareB ? d->modeDecayScaleB : 1.0f;
            for (int m = 0; m < kNumModes; ++m)
                modes.setDecayMs (m, bDec * d->modeDecay[static_cast<std::size_t> (m)] * bScale);
            for (auto& w : wires)
            {
                if (w.noiseEnv.isActive())
                    w.noiseEnv.setDecayMs (d->noiseDecayMs.eval (in.decay01) * w.velDecScale * w.decayScale);
            }
            cachedDecay = in.decay01;
        }
        if (std::fabs (in.tuneSt - cachedTune) > 1.0e-3f)
        {
            cachedTune = in.tuneSt;
            cachedPitchRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f));
            cachedBendScale = pitchBendScale (cachedPitchRatio);
        }

        const float bEnv1 = bodyEnv1.next();
        const float bEnv2 = bodyEnv2.next();
        const float pEnv = pitchEnv.next();

        const float baseHz = (isSnareB ? d->baseFreqHzB : d->baseFreqHzA) * cachedPitchRatio * in.pitchRatioVar;
        const float gearBodyScale = clampf (1.0f - 0.50f * in.gearBodyNoise, 0.30f, 1.50f);
        const float bodyMix = (1.05f - 0.50f * curTone) * gearBodyScale;
        const float pDepth = in.gearPitchDepth * cachedBendScale;

        // Classic dual 808 resonant bodies + upper shell/membrane modes scaled by Tone.
        const float pitchMult = 1.0f + d->pitchDepth.eval (in.punch01) * pDepth * pEnv;
        const float osc1 = bodyOsc1.nextSine (baseHz * pitchMult) * bEnv1;
        const float osc2 = bodyOsc2.nextSine (baseHz * d->body2Ratio * pitchMult) * bEnv2;
        const float modePitch = baseHz * (1.0f + 0.65f * (pitchMult - 1.0f));
        float modesSum = 0.0f;
        for (int m = 0; m < kNumModes; ++m)
            modesSum += modes.next (m, modePitch * d->modeRatios[static_cast<std::size_t> (m)]);
        const float modePresence = d->modePresence.eval (curTone) * (isSnareB ? d->modePresenceB : 1.0f) * gearBodyScale;
        return (osc1 * d->osc1Level + osc2 * d->osc2Level * d->osc2Tone.eval (curTone)) * bodyMix + modesSum * modePresence;
    }

    /** Next wire envelope value of one layer (0 once it is idle); call once per active layer and sample.
        noiseHoldMs keeps the wire at its peak after the attack before the decay starts (0 = none). */
    float nextWireEnv (std::size_t idx) noexcept
    {
        auto& w = wires[idx];
        if (w.holdLeft > 0 && w.noiseEnv.isDecaying())
        {
            --w.holdLeft;
            return w.noiseEnv.current();
        }
        return w.noiseEnv.next();
    }

    /** Rate-invariant pre-filtered noise -> half-wave rectification -> post-HP -> dynamic LP. */
    float processWireLayer (std::size_t idx, const SharedWireLayer& layer, float nEnv, float sEnv, float white,
                            float punch01, float gearNoiseScale) noexcept
    {
        auto& w = wires[idx];
        if (w.coeffCountdown <= 0)
        {
            updateLayerFilters (w, layer, curTone, nEnv, sEnv);
            w.coeffCountdown = kUpdateInterval;
        }
        --w.coeffCountdown;

        const float vb = layer.velBright;
        const float velSnappyScale = 0.24f + 0.76f * vb;
        // SD SNAPPY sets the snappy level; Tone balances the two bodies instead.
        const float snappyMix = d->snappyMix.eval (punch01) * velSnappyScale * gearNoiseScale;
        const float snapAmt = d->snapAmt.eval (punch01) * (0.14f + 0.86f * vb * vb) * gearNoiseScale;

        const float preBand = w.preLp.processLP (layer.noiseHp.processHP (white * noiseGain));
        // wireClip: soft knee on the noise before the rectifier lowers the crest factor of the snappy, so its
        // sample-to-sample jumps stay near those of the SNAP engine (0 = off). The stick snap keeps the raw band.
        const float rectIn = d->wireClip > 0.0f ? d->wireClip * std::tanh (preBand / d->wireClip) : preBand;
        const float rectified = std::max (0.0f, rectIn) * d->rectGain;
        const float rectHp = w.rectHp.processHP (rectified);
        const float snappyNoise = layer.noiseLp.processLP (rectHp);
        const float snappy = snappyNoise * nEnv * snappyMix * 1.02f;
        const float stickSnap = (preBand * 0.44f + rectHp * 0.78f) * sEnv * snapAmt * 0.78f;
        return snappy + stickSnap;
    }

    float saturate (float sample, float drive01, float velBright) const noexcept
    {
        return voiceSatSym (sample * d->outLevel, drive01, velBright, d->satWarmth);
    }

private:
    static constexpr int kNumModes = 3;
    static constexpr int kUpdateInterval = 32;

    struct Wire
    {
        ExpEnv noiseEnv;
        SvfFilter preLp;
        SvfFilter rectHp;
        int coeffCountdown = 0;
        int holdLeft = 0;
        float velDecScale = 1.0f;
        float decayScale = 1.0f;
    };

    static constexpr float pitchBendScale (float pitchRatio) noexcept
    {
        // Keeps the pitch-bend excursion bounded in Hz when tuned upward (exactly 1 for tuneSt <= 0).
        return pitchRatio > 1.0f ? (1.0f / pitchRatio) : 1.0f;
    }

    void updateLayerFilters (Wire& w, const SharedWireLayer& layer, float tone, float nEnv, float sEnv) const noexcept
    {
        const float velCutScale = (0.42f + 0.58f * layer.velBright) * layer.filterScale;
        const float fScale = layer.filterScale;
        const float bShift = isSnareB ? d->filterShiftB : 1.0f;

        // Pre-rectification band-limiting keeps noise RMS and intermodulation invariant across 44.1 / 48 / 96 kHz.
        const float preHpHz = clampf (d->preHpHz.eval (tone) * bShift * fScale, 500.0f, 9000.0f);
        const float preLpHz = clampf (d->preLpHz.eval (tone) * velCutScale, 2800.0f, d->preLpMaxHz);
        layer.noiseHp.setParams (preHpHz, 0.80f);
        w.preLp.setParams (preLpHz, 0.707f);

        // Post-rectification HP removes DC and the low beating products of half-wave rectification.
        const float rectHpHz = clampf (d->rectHpHz.eval (tone) * bShift * fScale, 600.0f, 10000.0f);
        w.rectHp.setParams (rectHpHz, 0.85f);

        // Final dynamic LP: WARM snappy roll-off that darkens in the tail.
        const float baseLp = clampf (d->airLpHz.eval (tone) * bShift * velCutScale, 2000.0f, d->airLpMaxHz);
        // airLpDampFloor/Depth: how far the LP closes as the wire envelope falls (808: 0.28/0.72).
        const float damp = d->airLpDampFloor + d->airLpDampDepth * std::sqrt (clampf (std::max (nEnv, sEnv), 0.0f, 1.0f));
        const float dynLpHz = clampf (baseLp * damp, 1100.0f, d->airLpMaxHz);
        layer.noiseLp.setParams (dynLpHz, 0.707f);
        layer.lastLpHz = dynLpHz;
    }

    const Snare808Data* d = &kDefaultSnare808Data;
    float samplesPerMs = 48.0f;
    bool isSnareB = false;
    float noiseGain = 1.0f;

    PolyBlepOsc bodyOsc1;
    PolyBlepOsc bodyOsc2;
    ExpEnv bodyEnv1;
    ExpEnv bodyEnv2;
    ExpEnv pitchEnv;
    ModalDrumHead<kNumModes> modes;
    SmoothParam toneSmooth;
    std::array<Wire, kNumWireLayers> wires {};

    float curTone = 0.5f;
    float cachedDecay = -1.0f;
    float cachedTune = 999.0f;
    float cachedPitchRatio = 1.0f;
    float cachedBendScale = 1.0f;
};

} // namespace reza::dsp
