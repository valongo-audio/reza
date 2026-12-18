#pragma once

// Snare drum synthesizer voice (circuits: 909, 808, 707; the 606 plays the 808 one).
// Pure C++17 DSP, zero JUCE dependency, zero allocations in audio path.
// The engine bodies re-charge continuously, decoupled from 4 polyphonic snare wire/noise
// tails that the voice allocates, ducks and fades.

#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "VoiceContract.h"
#include "../engines/909/Snare909.h"
#include "../engines/808/Snare808.h"
#include "../engines/707/Snare707.h"
#include "../engines/ModelCircuits.h"
#include "../engines/syn/SynVoice.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

class SnareVoice
{
public:
    /** Profile of this voice's slot (SYN) read from an --engine-data override; null restores the compiled one. */
    void setSynData (const SynProfileData* data) noexcept
    {
        synData = data;
        bindSyn();
    }

    explicit SnareVoice (bool secondary = false) noexcept
        : isSnareB (secondary)
    {
        snare909.setSecondary (secondary);
        snare707.setSecondary (secondary);
        initBanks (snare808Banks, kSnare808Banks);
    }

    void setSecondary (bool secondary) noexcept
    {
        isSnareB = secondary;
        snare909.setSecondary (secondary);
        snare707.setSecondary (secondary);
        bindSyn();
    }

    /** Data of the 707 ROM this voice plays (Snare A or B); null restores the compiled one. */
    void setSnare707Data (const Rom707Data* engineData) noexcept
    {
        snare707.setData (engineData);
    }

    void setSnare909Data (const Snare909Data* data) noexcept
    {
        snare909.setData (data);
    }

    /** Data of the 808 circuit for `m` (808 or 606); null restores that engine's compiled data. */
    void setSnare808Data (const Snare808Data* engineData, Model m = Model::MWarm) noexcept
    {
        setBankData (snare808Banks, kSnare808Banks, bank808 (m), engineData);
    }

    static constexpr float baseFreqHz (Model m, bool isSecondary = false) noexcept
    {
        const auto r = routeOf (m);
        switch (r.circuit)
        {
            case Circuit::C909:
                return Snare909::baseFreqHz (isSecondary);
            case Circuit::C808:
            {
                const auto& d = *kSnare808Banks[static_cast<std::size_t> (r.bank)];
                return isSecondary ? d.baseFreqHzB : d.baseFreqHzA;
            }
            case Circuit::CSyn:
                return kDefaultSynSnareData.baseHz[isSecondary ? 1 : 0];
            case Circuit::C707:
                return Snare707::baseFreqHz (isSecondary);
        }
        return Snare909::baseFreqHz (isSecondary);
    }

    void prepare (double sr, std::uint32_t seedOffset = 0u) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        baseSeed = 0x534e4152u ^ (seedOffset * 2654435761u) ^ (isSnareB ? 0x6a09e667u : 0x0u);
        overlapRampSamples = std::max (1.0f, static_cast<float> (sampleRate) * 0.012f); // 12 ms smooth overlap ramp
        stealFadeSamples   = std::max (1.0f, static_cast<float> (sampleRate) * 0.010f); // 10 ms musical steal fade
        rapidRollThresh    = std::max (1, static_cast<int> (sampleRate * 0.090));       // 90 ms roll detection

        snare909.prepare (sampleRate, isSnareB, snare909.getData());
        for (auto& s8 : snare808Banks)
            s8.prepare (sampleRate, isSnareB);
        snare707.prepare (sampleRate);

        for (auto& w : wireLayers)
        {
            w.snapEnv.prepare (sampleRate);
            w.noiseHp.prepare (sampleRate);
            w.noiseBp.prepare (sampleRate);
            w.noiseLp.prepare (sampleRate);
        }

        sympEnv.prepare (sampleRate);
        sympHp.prepare (sampleRate);
        sympBp.prepare (sampleRate);
        sympLp.prepare (sampleRate);

        bindSyn();

        syn.prepare (sampleRate, baseSeed);

        dcBlocker.prepare (sampleRate);

        reset();
    }

    void reset() noexcept
    {
        noise.seed (baseSeed);

        for (auto& w : wireLayers)
            w.reset();
        wireHitCounter = 0u;
        samplesSinceTrigger = 1000000;

        sympEnv.reset();
        sympHp.reset();
        sympBp.reset();
        sympLp.reset();
        sympBaseLpHz = 6200.0f;
        sympLastLpHz = -1.0f;

        dcBlocker.reset();
        snare909.reset();
        for (auto& s8 : snare808Banks)
            s8.reset();
        snare707.reset();
        syn.reset();
        activeModel = Model::MClub;

        velAmp = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        lastBodyDecayMs = 120.0f;
        varState = baseSeed ^ 0x6c8e9cf5u;
        microVar = {};
    }

    void trigger (float velocity01, const VoiceControl& ctrl) noexcept
    {
        // The engine of the hit, not the live `model`, runs until the next hit.
        if (ctrl.model != activeModel)
            leaveEngine (activeModel);
        activeModel = ctrl.model;

        const bool isRapidRoll = (samplesSinceTrigger < rapidRollThresh);
        samplesSinceTrigger = 0;

        velAmp = velocityGain (velocity01, ctrl.gearVelCurve);
        velBright = velocityBright (velocity01, ctrl.gearVelCurve);
        velDecScale = velocityDecayScale (velocity01);
        microVar = nextMicroVariation (varState, ctrl.humanize01, ctrl.humanizeHand);

        // SYN is one circuit per hit, like the 707: no shell body, no wire layers.
        if (routeOf (activeModel).circuit == Circuit::CSyn)
        {
            syn.trigger (synTriggerInput (ctrl, velAmp, velBright, microVar));
            return;
        }

        // The 707 is one ROM per hit: no shell body, no wire layers.
        if (routeOf (activeModel).circuit == Circuit::C707)
        {
            snare707.trigger (rom707Trigger (ctrl, velAmp, velBright, microVar));
            return;
        }

        const float decay = clampf (ctrl.decay01, 0.0f, 1.0f);
        const float punch = clampf (ctrl.punch01, 0.0f, 1.0f);

        // Soften attack on ghost notes (0.25 ms accent -> 1.3-1.7 ms ghost) + L/R hand feel
        const float bodyAttMs  = velocityAttackMs (velBright, 0.25f, 1.45f) * microVar.attackScale;
        const float noiseAttMs = velocityAttackMs (velBright, 0.25f, 1.65f) * microVar.attackScale;
        const float snapAttMs  = velocityAttackMs (velBright, 0.18f, 1.25f) * microVar.attackScale;
        const float velPitchTarget = 0.28f + 0.72f * velBright;

        // Allocate a decoupled polyphonic wire/noise tail layer (4-voice pool, 12 ms smooth overlap ramp, 10 ms steal fade).
        int chosen = -1;
        for (int i = 0; i < kNumWireLayers; ++i)
        {
            if (! isWireSlotActive (static_cast<std::size_t> (i)))
            {
                chosen = i;
                break;
            }
        }
        if (chosen < 0)
        {
            int best = 0;
            for (int i = 1; i < kNumWireLayers; ++i)
            {
                const auto& b = wireLayers[static_cast<std::size_t> (best)];
                const auto& c = wireLayers[static_cast<std::size_t> (i)];
                if (c.fading && ! b.fading)
                    best = i;
                else if (c.fading && b.fading && c.fadeGain < b.fadeGain)
                    best = i;
                else if (! c.fading && ! b.fading && c.hitOrder < b.hitOrder)
                    best = i;
            }
            chosen = best;
        }

        // Smoothly duck older active wire tails over 12 ms during rapid rolls without 1-sample clicks.
        int oldestNonFading = -1;
        int nonFadingCount = 0;
        for (int i = 0; i < kNumWireLayers; ++i)
        {
            auto& w = wireLayers[static_cast<std::size_t> (i)];
            if (i != chosen && isWireSlotActive (static_cast<std::size_t> (i)) && ! w.fading)
            {
                ++nonFadingCount;
                if (oldestNonFading < 0 || w.hitOrder < wireLayers[static_cast<std::size_t> (oldestNonFading)].hitOrder)
                    oldestNonFading = i;

                const float duckFactor = isRapidRoll ? 0.62f : 0.80f;
                w.overlapTarget = std::max (0.06f, w.overlapTarget * duckFactor);
                if (w.overlapTrim > w.overlapTarget)
                    w.overlapStep = (w.overlapTrim - w.overlapTarget) / overlapRampSamples;
            }
        }
        if (nonFadingCount >= kNumWireLayers - 1 && oldestNonFading >= 0)
            wireLayers[static_cast<std::size_t> (oldestNonFading)].startFadeOut (stealFadeSamples);

        auto& layer = wireLayers[static_cast<std::size_t> (chosen)];
        layer.velAmp = velAmp;
        layer.velBright = velBright;
        layer.microVar = microVar;
        layer.overlapTrim = 1.0f;
        layer.overlapTarget = 1.0f;
        layer.overlapStep = 0.0f;
        layer.fading = false;
        layer.fadeGain = 1.0f;
        layer.fadeStep = 0.0f;
        layer.hitOrder = ++wireHitCounter;

        layer.noiseHp.reset();
        layer.noiseBp.reset();
        layer.noiseLp.reset();
        layer.snapEnv.reset();

        // No `default`: -Wswitch flags a new circuit that lacks its case.
        const auto route = routeOf (activeModel);
        switch (route.circuit)
        {
            case Circuit::C909:
            {
                const bool wasBodyActive = snare909.isBodyActive();
                const float rawBodyDecayMs = snare909.getData()->bodyDecayMs.eval (decay) * velDecScale * microVar.decayScale;
                // If a soft ghost note taps a louder ringing body, avoid abruptly cutting the existing body decay.
                const float body1DecayMs = (wasBodyActive && snare909.bodyLevel() > velAmp * 1.45f)
                    ? (0.72f * lastBodyDecayMs + 0.28f * rawBodyDecayMs)
                    : rawBodyDecayMs;
                lastBodyDecayMs = body1DecayMs;

                Snare909::SharedWireLayer sharedLayer {
                    layer.noiseHp, layer.noiseBp, layer.noiseLp, layer.lastLpHz, layer.velBright, layer.microVar
                };
                snare909.trigger ({
                    decay, clampf (ctrl.tone01, 0.0f, 1.0f), punch, ctrl.tuneSt, ctrl.gearPitchTime,
                    velAmp, velBright, velDecScale, bodyAttMs, body1DecayMs, noiseAttMs, snapAttMs,
                    velPitchTarget, microVar, wasBodyActive, chosen
                }, sharedLayer, layer.snapEnv);
                break;
            }
            case Circuit::C808:
            {
                auto& snare808 = snare808Banks[static_cast<std::size_t> (route.bank)];
                const bool wasBodyActive = snare808.isBodyActive();
                const float rawBodyDecayMs = snare808.computeBodyDecayMs (decay) * velDecScale * microVar.decayScale;
                // If a soft ghost note taps a louder ringing body, avoid abruptly cutting the existing body decay.
                const float body1DecayMs = (wasBodyActive && snare808.bodyLevel() > velAmp * 1.45f)
                    ? (0.72f * lastBodyDecayMs + 0.28f * rawBodyDecayMs)
                    : rawBodyDecayMs;
                lastBodyDecayMs = body1DecayMs;

                snare909.resetWire (static_cast<std::size_t> (chosen));
                Snare808::SharedWireLayer sharedLayer { layer.noiseHp, layer.noiseLp, layer.lastLpHz, layer.velBright,
                                                        layer.microVar.filterScale };
                snare808.trigger ({
                    decay, clampf (ctrl.tone01, 0.0f, 1.0f), punch, ctrl.tuneSt, ctrl.gearPitchTime,
                    velAmp, velBright, velDecScale, bodyAttMs, body1DecayMs, noiseAttMs, snapAttMs,
                    velPitchTarget, microVar.decayScale, wasBodyActive, chosen
                }, sharedLayer, layer.snapEnv);
                break;
            }
            case Circuit::CSyn:
            case Circuit::C707:
                break; // triggered above, before the wire layers
        }
    }

    /**
     * Excites a subtle wire-only sympathetic buzz on Snare A when Kick or Tom fires.
     * Never triggers tonal shell body or stick snap; zero allocations.
     */
    void exciteSympathetic (float strength01, const VoiceControl& ctrl) noexcept
    {
        const float s = clampf (strength01, 0.0f, 1.0f);
        if (s <= 1.0e-4f)
            return;

        const float decay = clampf (ctrl.decay01, 0.0f, 1.0f);
        const float tone  = clampf (ctrl.tone01,  0.0f, 1.0f);
        const float decMs = expRange (decay, 58.0f, 175.0f) * (0.72f + 0.38f * s);
        const float targetAmp = s * 0.16f;

        sympHp.setParams (1350.0f, 0.80f);
        sympBp.setParams (expRange (tone, 2200.0f, 4400.0f), 1.45f);
        sympBaseLpHz = expRange (tone, 4800.0f, 9200.0f);
        sympLp.setParams (sympBaseLpHz, 0.72f);
        sympLastLpHz = sympBaseLpHz;

        // Soft 3.2 ms air-coupled attack, continuous recharge if already buzzing
        sympEnv.recharge (3.2f, decMs, targetAmp, 0.12f, 0.20f);
    }

    float process (const VoiceControl& ctrl) noexcept
    {
        if (! isActive())
            return 0.0f;

        if (samplesSinceTrigger < 1000000)
            ++samplesSinceTrigger;

        const float decay = clampf (ctrl.decay01, 0.0f, 1.0f);
        const float tone  = clampf (ctrl.tone01,  0.0f, 1.0f);
        const float punch = clampf (ctrl.punch01, 0.0f, 1.0f);
        const float drive = clampf (ctrl.drive01, 0.0f, 1.0f);

        float sample = 0.0f;
        const auto route = routeOf (activeModel);
        switch (route.circuit)
        {
            case Circuit::C909:
            {
                const float bodySig = snare909.processBody ({
                    decay, tone, punch, ctrl.tuneSt, ctrl.gearBodyNoise, ctrl.gearPitchDepth,
                    velDecScale, microVar.decayScale, microVar.pitchRatio
                });

                const float gearNoiseScale = clampf (1.0f + 0.60f * ctrl.gearBodyNoise, 0.30f, 1.65f);
                float wireSum = 0.0f;
                for (std::size_t li = 0; li < wireLayers.size(); ++li)
                {
                    auto& w = wireLayers[li];
                    if (! isWireSlotActive (li))
                        continue;

                    const float sEnv = w.snapEnv.next();
                    const float white = noise.nextWhite();

                    Snare909::SharedWireLayer sharedLayer { w.noiseHp, w.noiseBp, w.noiseLp, w.lastLpHz, w.velBright, w.microVar };
                    const float layerOut = snare909.processWireLayer (li, sharedLayer, sEnv, white, punch, gearNoiseScale);
                    wireSum += scaleWireLayer (li, layerOut);
                }

                // Optional sympathetic wire buzz excited by Kick / Toms
                wireSum += processSympathetic();

                sample = snare909.saturate (bodySig + wireSum, drive, velBright);
                break;
            }
            case Circuit::C808:
            {
                auto& snare808 = snare808Banks[static_cast<std::size_t> (route.bank)];
                const float bodySig = snare808.processBody ({
                    decay, tone, punch, ctrl.tuneSt, ctrl.gearBodyNoise, ctrl.gearPitchDepth,
                    velDecScale, microVar.decayScale, microVar.pitchRatio
                });

                const float gearNoiseScale = clampf (1.0f + 0.60f * ctrl.gearBodyNoise, 0.30f, 1.65f);
                float wireSum = 0.0f;
                for (std::size_t li = 0; li < wireLayers.size(); ++li)
                {
                    auto& w = wireLayers[li];
                    if (! isWireSlotActive (li))
                        continue;

                    const float nEnv = snare808.nextWireEnv (li);
                    const float sEnv = w.snapEnv.next();
                    const float white = noise.nextWhite();

                    Snare808::SharedWireLayer sharedLayer { w.noiseHp, w.noiseLp, w.lastLpHz, w.velBright, w.microVar.filterScale };
                    const float layerOut = snare808.processWireLayer (li, sharedLayer, nEnv, sEnv, white, punch, gearNoiseScale);
                    wireSum += scaleWireLayer (li, layerOut);
                }

                wireSum += processSympathetic();

                sample = snare808.saturate (bodySig + wireSum, drive, velBright);
                break;
            }
            case Circuit::CSyn:
                // The sympathetic buzz still runs out, so an excited voice never stays active.
                sample = syn.process (synProcessInput (ctrl)) + processSympathetic();
                break;
            case Circuit::C707:
                // The sympathetic buzz still runs out, so an excited voice never stays active.
                sample = snare707.process (rom707Process (ctrl)) + processSympathetic();
                break;
        }

        sample = dcBlocker.process (sample);
        return sanitize (sample);
    }

    bool isActive() const noexcept
    {
        if (snare909.isActive() || anyActive (snare808Banks) || snare707.isActive() || syn.isActive() || sympEnv.isActive())
            return true;
        for (const auto& w : wireLayers)
        {
            if (w.isActive())
                return true;
        }
        return false;
    }

private:
    void bindSyn() noexcept
    {
        syn.setProfile (synData != nullptr ? synData : &kDefaultSynSnareData, isSnareB ? 1u : 0u);
    }

    static constexpr int kNumWireLayers = Snare909::kNumWireLayers;

    static_assert (Snare808::kNumWireLayers == kNumWireLayers);

    bool isWireSlotActive (std::size_t idx) const noexcept
    {
        if (wireLayers[idx].isActive() || snare909.isWireActive (idx))
            return true;
        for (const auto& s8 : snare808Banks)
            if (s8.isWireActive (idx))
                return true;
        return false;
    }

    /** Overlap ducking and steal fade of one wire layer (common to every engine). */
    float scaleWireLayer (std::size_t li, float layerOut) noexcept
    {
        auto& w = wireLayers[li];
        if (w.overlapTrim > w.overlapTarget)
        {
            w.overlapTrim -= w.overlapStep;
            if (w.overlapTrim <= w.overlapTarget)
            {
                w.overlapTrim = w.overlapTarget;
                w.overlapStep = 0.0f;
            }
        }

        float scaledLayer = layerOut * w.velAmp * w.overlapTrim;
        if (w.fading)
        {
            scaledLayer *= w.fadeGain;
            w.fadeGain -= w.fadeStep;
            if (w.fadeGain <= 0.0f)
            {
                w.reset();
                snare909.resetWire (li);
                for (auto& s8 : snare808Banks)
                    s8.resetWire (li);
            }
        }
        return scaledLayer;
    }

    /** Silences the engine a model change leaves behind, so its tail cannot keep the voice active. */
    void leaveEngine (Model m) noexcept
    {
        const auto route = routeOf (m);
        switch (route.circuit)
        {
            case Circuit::C909:
                snare909.reset();
                break;
            case Circuit::C808:
                snare808Banks[static_cast<std::size_t> (route.bank)].reset();
                break;
            case Circuit::CSyn:
                syn.reset();
                break;
            case Circuit::C707:
                snare707.reset();
                break;
        }
        for (auto& w : wireLayers)
            w.reset();
    }

    float processSympathetic() noexcept
    {
        if (! sympEnv.isActive())
            return 0.0f;

        const float sEnv = sympEnv.next();
        const float sWhite = noise.nextWhite();
        const float sNorm = clampf (sEnv / 0.16f, 0.0f, 1.0f);
        const float sDamp = 0.34f + 0.66f * std::sqrt (sNorm);
        const float sLpHz = clampf (sympBaseLpHz * sDamp, 1200.0f, 12000.0f);
        if (std::fabs (sLpHz - sympLastLpHz) > sympLastLpHz * 0.02f)
        {
            sympLp.setParams (sLpHz, 0.72f);
            sympLastLpHz = sLpHz;
        }
        const float sHp = sympHp.processHP (sWhite);
        const float sBp = sympBp.processBP (sWhite);
        const float buzzSig = sympLp.processLP (sHp * 0.45f + sBp * 0.80f);
        return buzzSig * sEnv;
    }

    struct WireLayer
    {
        ExpEnv snapEnv;
        SvfFilter noiseHp;
        SvfFilter noiseBp;
        SvfFilter noiseLp;

        float velAmp = 0.0f;
        float velBright = 0.0f;
        float lastLpHz = -1.0f;

        float overlapTrim = 1.0f;
        float overlapTarget = 1.0f;
        float overlapStep = 0.0f;
        bool fading = false;
        float fadeGain = 1.0f;
        float fadeStep = 0.0f;
        std::uint32_t hitOrder = 0u;
        MicroVariation microVar {};

        void reset() noexcept
        {
            snapEnv.reset();
            noiseHp.reset();
            noiseBp.reset();
            noiseLp.reset();
            velAmp = 0.0f;
            velBright = 0.0f;
            lastLpHz = -1.0f;
            overlapTrim = 1.0f;
            overlapTarget = 1.0f;
            overlapStep = 0.0f;
            fading = false;
            fadeGain = 1.0f;
            fadeStep = 0.0f;
            hitOrder = 0u;
            microVar = {};
        }

        void startFadeOut (float fadeSamples) noexcept
        {
            const float step = fadeGain / std::max (1.0f, fadeSamples);
            if (! fading || step > fadeStep)
                fadeStep = step;
            fading = true;
        }

        bool isActive() const noexcept
        {
            return snapEnv.isActive();
        }
    };

    bool isSnareB = false;
    float overlapRampSamples = 529.2f;
    float stealFadeSamples = 441.0f;
    int rapidRollThresh = 3969;
    int samplesSinceTrigger = 1000000;

    std::uint32_t baseSeed = 0x534e4152u;
    std::uint32_t varState = 0x534e4152u;
    NoiseGen noise;
    MicroVariation microVar {};

    std::array<WireLayer, kNumWireLayers> wireLayers {};
    std::uint32_t wireHitCounter = 0u;

    ExpEnv sympEnv;
    SvfFilter sympHp;
    SvfFilter sympBp;
    SvfFilter sympLp;
    float sympBaseLpHz = 6200.0f;
    float sympLastLpHz = -1.0f;

    DcBlocker dcBlocker;
    Snare909 snare909;
    std::array<Snare808, kBanks808> snare808Banks; // one per engine on the 808 circuit (808, 606)
    Snare707 snare707;
    SynCircuit syn;
    const SynProfileData* synData = nullptr; // nullptr = the compiled profile of the slot
    Model activeModel = Model::MClub;

    float velAmp = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float lastBodyDecayMs = 120.0f;
};

static_assert (VoiceContractCheck<SnareVoice>::value);
static_assert (HasExciteSympathetic<SnareVoice>::value);

} // namespace reza::dsp
