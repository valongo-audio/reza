#pragma once

// Kick drum synthesizer voice (circuits: 909, 808, 707; the 606 plays the 808 one).
// Pure C++17 DSP, zero JUCE dependency, zero allocations in audio path.
// Continuous analog sub-bass body re-charge + superimposed click transient layers for click-free 10-35 ms flams.

#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "VoiceContract.h"
#include "../engines/909/Kick909.h"
#include "../engines/808/Kick808.h"
#include "../engines/707/Kick707.h"
#include "../engines/ModelCircuits.h"
#include "../engines/syn/SynVoice.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

class KickVoice
{
public:
    /** Profile of this voice's slot (SYN) read from an --engine-data override; null restores the compiled one. */
    void setSynData (const SynProfileData* data) noexcept
    {
        synData = data;
        bindSyn();
    }

    explicit KickVoice (bool secondary = false) noexcept
        : isKickB (secondary)
    {
        kick909.setSecondary (secondary);
        kick707.setSecondary (secondary);
        initBanks (kick808, kKick808Banks);
    }

    void setSecondary (bool secondary) noexcept
    {
        isKickB = secondary;
        kick909.setSecondary (secondary);
        kick707.setSecondary (secondary);
        bindSyn();
    }

    /** Data of the 707 ROM this voice plays (Kick A or B); null restores the compiled one. */
    void setKick707Data (const Rom707Data* engineData) noexcept
    {
        kick707.setData (engineData);
    }

    void setKick909Data (const Kick909Data* data) noexcept
    {
        kick909.setData (data);
    }

    /** Data of the 808 circuit for `m` (808 or 606); null restores that engine's compiled data. */
    void setKick808Data (const Kick808Data* engineData, Model m = Model::MWarm) noexcept
    {
        setBankData (kick808, kKick808Banks, bank808 (m), engineData);
    }

    static constexpr float baseFreqHz (Model m, bool isSecondary = false) noexcept
    {
        const auto r = routeOf (m);
        switch (r.circuit)
        {
            case Circuit::C909:
                return Kick909::baseFreqHz (isSecondary); // A: A1, B: G1 (deep chesty 909 B)
            case Circuit::C808:
            {
                const auto& d = *kKick808Banks[static_cast<std::size_t> (r.bank)];
                return isSecondary ? d.baseFreqHzB : d.baseFreqHzA;
            }
            case Circuit::CSyn:
                return kDefaultSynKickData.baseHz[isSecondary ? 1 : 0];
            case Circuit::C707:
                return Kick707::baseFreqHz (isSecondary);
        }
        return Kick909::baseFreqHz (isSecondary);
    }

    void prepare (double sr, std::uint32_t seedOffset = 0u) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        baseSeed = 0x4b49434bu ^ (seedOffset * 2654435761u) ^ (isKickB ? 0x1b873593u : 0x0u);

        kick909.prepare (sampleRate, isKickB, kick909.getData());
        for (auto& k : kick808)
            k.prepare (sampleRate, isKickB);
        kick707.prepare (sampleRate);
        bindSyn();
        syn.prepare (sampleRate, baseSeed);
        dcBlocker.prepare (sampleRate);

        for (auto& c : clicks)
        {
            c.clickOsc.prepare (sampleRate);
            c.clickEnv.prepare (sampleRate);
            c.noiseEnv.prepare (sampleRate);
            c.clickBp.prepare (sampleRate);
        }

        reset();
    }

    void reset() noexcept
    {
        noise.seed (baseSeed);
        kick909.reset();
        for (auto& k : kick808)
            k.reset();
        kick707.reset();
        dcBlocker.reset();
        resetClicks();
        syn.reset();
        activeModel = Model::MClub;

        velAmp = 0.0f;
        velBright = 0.0f;
        varState = baseSeed ^ 0xa5a5f0f0u;
        microVar = {};
    }

    void trigger (float velocity01, const VoiceControl& ctrl) noexcept
    {
        // The engine of the hit, not the live `model`, runs until the next hit.
        if (ctrl.model != activeModel)
            leaveEngine (activeModel);
        activeModel = ctrl.model;

        velAmp = velocityGain (velocity01, ctrl.gearVelCurve);
        velBright = velocityBright (velocity01, ctrl.gearVelCurve);
        microVar = nextMicroVariation (varState, ctrl.humanize01, ctrl.humanizeHand);

        const float decay = clampf (ctrl.decay01, 0.0f, 1.0f);
        const float tone  = clampf (ctrl.tone01,  0.0f, 1.0f);
        const float punch = clampf (ctrl.punch01, 0.0f, 1.0f);

        const float bodyAttMs      = velocityAttackMs (velBright, 0.22f, 1.25f) * microVar.attackScale;
        const float clickAttMs     = velocityAttackMs (velBright, 0.16f, 0.95f) * microVar.attackScale;
        const float velPitchTarget = 0.45f + 0.55f * velBright;

        // No `default`: -Wswitch flags a new circuit that lacks its case.
        const auto route = routeOf (activeModel);
        switch (route.circuit)
        {
            case Circuit::C909:
            {
                const int cIdx = claimClick();
                const bool wasRinging = kick909.isBodyRinging();
                Kick909::Shared shared { noise, clicks };
                kick909.trigger ({
                    decay, tone, punch, ctrl.tuneSt, ctrl.gearPitchTime,
                    velAmp, velBright, microVar.decayScale,
                    bodyAttMs, clickAttMs, velPitchTarget,
                    wasRinging, cIdx
                }, shared);
                break;
            }
            case Circuit::C808:
            {
                auto& k = kick808[static_cast<std::size_t> (route.bank)];
                k.trigger ({
                    decay, tone, punch, ctrl.tuneSt, ctrl.gearPitchTime,
                    velAmp, velBright, microVar.decayScale,
                    bodyAttMs, clickAttMs, velPitchTarget, microVar.phaseOffset,
                    k.isBodyRinging()
                });
                break;
            }
            case Circuit::CSyn:
                syn.trigger (synTriggerInput (ctrl, velAmp, velBright, microVar));
                break;
            case Circuit::C707:
                kick707.trigger (rom707Trigger (ctrl, velAmp, velBright, microVar));
                break;
        }
    }

    float process (const VoiceControl& ctrl) noexcept
    {
        if (! isActive())
            return 0.0f;

        float sample = 0.0f;
        const auto route = routeOf (activeModel);
        switch (route.circuit)
        {
            case Circuit::C909:
            {
                Kick909::Shared shared { noise, clicks };
                sample = kick909.process ({
                    clampf (ctrl.decay01, 0.0f, 1.0f),
                    clampf (ctrl.tone01,  0.0f, 1.0f),
                    clampf (ctrl.punch01, 0.0f, 1.0f),
                    clampf (ctrl.drive01, 0.0f, 1.0f),
                    ctrl.tuneSt,
                    ctrl.gearPitchDepth,
                    ctrl.gearBodyNoise,
                    velBright,
                    microVar.decayScale,
                    microVar.pitchRatio
                }, shared);
                break;
            }
            case Circuit::C808:
                sample = kick808[static_cast<std::size_t> (route.bank)].process ({
                    clampf (ctrl.decay01, 0.0f, 1.0f),
                    clampf (ctrl.tone01,  0.0f, 1.0f),
                    clampf (ctrl.punch01, 0.0f, 1.0f),
                    clampf (ctrl.drive01, 0.0f, 1.0f),
                    ctrl.tuneSt,
                    ctrl.gearPitchDepth,
                    ctrl.gearBodyNoise,
                    microVar.decayScale,
                    microVar.pitchRatio
                }, noise);
                break;
            case Circuit::CSyn:
                sample = syn.process (synProcessInput (ctrl));
                break;
            case Circuit::C707:
                // No DC blocker on the 707: the ROM ends in zeros without DC and the symmetric saturation
                // adds none, while the 18 Hz high-pass rotated the phase of the flat 57 Hz body (+2.8 dB overshoot,
                // -4 dB at 50-80 Hz) and left a 47 ms tail after the ROM.
                return sanitize (kick707.process (rom707Process (ctrl)));
        }
        return sanitize (dcBlocker.process (sample));
    }

    bool isActive() const noexcept
    {
        return kick909.isActive() || anyActive (kick808) || kick707.isActive() || syn.isActive() || clicks[0].isActive() || clicks[1].isActive();
    }

private:
    void bindSyn() noexcept
    {
        syn.setProfile (synData != nullptr ? synData : &kDefaultSynKickData, isKickB ? 1u : 0u);
    }

    using ClickLayer = KickClickLayer;

    /** Silences the engine a model change leaves behind, so its tail cannot keep the voice active. */
    void leaveEngine (Model m) noexcept
    {
        const auto route = routeOf (m);
        switch (route.circuit)
        {
            case Circuit::C909:
                kick909.reset();
                resetClicks();
                break;
            case Circuit::C808:
                kick808[static_cast<std::size_t> (route.bank)].reset();
                break;
            case Circuit::CSyn:
                syn.reset();
                break;
            case Circuit::C707:
                kick707.reset();
                dcBlocker.reset(); // idle during the 707: the next engine starts it from rest
                break;
        }
    }

    void resetClicks() noexcept
    {
        for (auto& c : clicks)
        {
            c.clickOsc.reset (0.0f);
            c.clickEnv.reset();
            c.noiseEnv.reset();
            c.clickBp.reset();
            c.noiseLpState = 0.0f;
            c.velAmp = 0.0f;
            c.velBright = 0.0f;
        }
        nextClickIdx = 0;
    }

    /** Picks an idle 909 click layer if available so overlapping flam clicks superimpose without cutting each other. */
    int claimClick() noexcept
    {
        int cIdx = nextClickIdx;
        for (int i = 0; i < static_cast<int> (clicks.size()); ++i)
        {
            if (! clicks[static_cast<std::size_t> (i)].isActive())
            {
                cIdx = i;
                break;
            }
        }
        nextClickIdx = (cIdx + 1) % static_cast<int> (clicks.size());
        auto& clk = clicks[static_cast<std::size_t> (cIdx)];
        clk.velAmp = velAmp;
        clk.velBright = velBright;
        clk.clickOsc.reset (microVar.phaseOffset);
        clk.clickBp.reset();
        clk.noiseLpState = 0.0f;
        return cIdx;
    }

    bool isKickB = false;
    std::uint32_t baseSeed = 0x4b49434bu;
    std::uint32_t varState = 0x4b49434bu;
    NoiseGen noise;
    MicroVariation microVar {};

    Kick909 kick909;
    std::array<Kick808, kBanks808> kick808; // one per engine on the 808 circuit (808, 606)
    Kick707 kick707;
    SynCircuit syn;
    const SynProfileData* synData = nullptr; // nullptr = the compiled profile of the slot
    Model activeModel = Model::MClub;

    std::array<ClickLayer, 2> clicks {};
    int nextClickIdx = 0;

    DcBlocker dcBlocker;

    float velAmp = 0.0f;
    float velBright = 0.0f;
};

static_assert (VoiceContractCheck<KickVoice>::value);

} // namespace reza::dsp
