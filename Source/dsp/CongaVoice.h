#pragma once

// Conga / Tonal Hand Percussion synthesizer voice for Reza (Slot 11, Bank B; engine: 909).
// Pure C++17 DSP (zero JUCE dependency, zero allocations, sample-rate agnostic).
// Free-running analog membrane oscillators + continuous envelope re-charge,
// decoupled 2-layer hand-slap transient, frequency-dependent body damping, and velocity character.

#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "VoiceContract.h"
#include "../engines/909/Conga909.h"
#include "../engines/808/Conga808.h"
#include "../engines/707/Conga707.h"
#include "../engines/ModelCircuits.h"
#include "../engines/syn/SynVoice.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace reza::dsp
{

class CongaVoice
{
public:
    /** Profile of this voice's slot (SYN) read from an --engine-data override; null restores the compiled one. */
    void setSynData (const SynProfileData* data) noexcept
    {
        synData = data;
        bindSyn();
    }

    CongaVoice() noexcept { initBanks (conga808Banks, kConga808Banks); }

    void setConga808Data (const Conga808Data* engineData, Model m = Model::MWarm) noexcept
    {
        setBankData (conga808Banks, kConga808Banks, bank808 (m), engineData);
    }

    void setConga707Data (const Conga707Data* engineData) noexcept
    {
        conga707.setData (engineData);
    }

    static constexpr float baseFreqHz (Model m) noexcept
    {
        const auto route = routeOf (m);
        switch (route.circuit)
        {
            case Circuit::C909:
                return Conga909::baseFreqHz();
            case Circuit::C808:
                return kConga808Banks[static_cast<std::size_t> (route.bank)]->baseFreqHz;
            case Circuit::CSyn:
                return kDefaultSynCongaData.baseHz[0];
            case Circuit::C707:
                return Conga707::baseFreqHz();
        }
        return Conga909::baseFreqHz();
    }

    void prepare (double sr, std::uint32_t seedOffset = 0u) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        baseSeed = 0x636f6e67u ^ (seedOffset * 0x9e3779b9u);

        bodyOsc.prepare (sampleRate);
        rimOsc.prepare (sampleRate);
        ampEnv.prepare (sampleRate);
        pitchEnv.prepare (sampleRate);
        bodyLp.prepare (sampleRate);
        for (auto& s : slaps)
        {
            s.env.prepare (sampleRate);
            s.bp.prepare (sampleRate);
        }
        for (auto& c808 : conga808Banks)
            c808.prepare (sampleRate);
        conga707.prepare (sampleRate);
        bindSyn();
        syn.prepare (sampleRate, baseSeed);
        dc.prepare (sampleRate);
        reset();
    }

    void reset() noexcept
    {
        bodyOsc.reset (0.0f);
        rimOsc.reset (0.18f);
        conga909.reset();
        for (auto& c808 : conga808Banks)
            c808.reset();
        conga707.reset();
        syn.reset();
        activeModel = Model::MClub;
        noise.seed (baseSeed);
        ampEnv.reset();
        pitchEnv.reset();
        bodyLp.reset();
        for (auto& s : slaps)
            s.reset();
        nextSlapIdx = 0;
        dc.reset();
        varState = baseSeed ^ 0x27d4eb2du;
    }

    void trigger (float velocity01, const VoiceControl& ctrl) noexcept
    {
        // The engine of the hit, not the live `model`, runs until the next hit.
        if (ctrl.model != activeModel)
            leaveEngine (activeModel);
        activeModel = ctrl.model;

        const float velGain = velocityGain (velocity01, ctrl.gearVelCurve);
        const float velBright = velocityBright (velocity01, ctrl.gearVelCurve);
        const float velDecScale = velocityDecayScale (velocity01);
        const MicroVariation microVar = nextMicroVariation (varState, ctrl.humanize01, ctrl.humanizeHand);

        // No `default`: -Wswitch flags a new circuit that lacks its case.
        const auto route = routeOf (activeModel);
        switch (route.circuit)
        {
            case Circuit::C909:
            {
                const int sIdx = claimSlap (velGain, velBright, microVar);
                Conga909::Shared shared { noise, bodyOsc, rimOsc, bodyLp, ampEnv, pitchEnv, slaps };
                conga909.trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                    clampf (ctrl.punch01, 0.0f, 1.0f),
                                    ctrl.gearPitchTime,
                                    velGain, velBright, velDecScale,
                                    microVar.attackScale, microVar.decayScale,
                                    microVar.filterScale, microVar.pitchRatio,
                                    sIdx }, shared);
                break;
            }
            case Circuit::C808:
                conga808Banks[static_cast<std::size_t> (route.bank)].trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                    clampf (ctrl.tone01,  0.0f, 1.0f),
                                    clampf (ctrl.punch01, 0.0f, 1.0f),
                                    ctrl.tuneSt, ctrl.gearPitchTime,
                                    velGain, velBright, velDecScale,
                                    velocityAttackMs (velBright, 0.25f, 1.50f) * microVar.attackScale,
                                    0.30f + 0.70f * velBright,
                                    microVar.decayScale, microVar.filterScale, microVar.pitchRatio,
                                    conga808Banks[static_cast<std::size_t> (route.bank)].isRinging() });
                break;
            case Circuit::CSyn:
                syn.trigger (synTriggerInput (ctrl, velGain, velBright, microVar));
                break;
            case Circuit::C707:
                conga707.trigger (rom707Trigger (ctrl, velGain, velBright, microVar));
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
                Conga909::Shared shared { noise, bodyOsc, rimOsc, bodyLp, ampEnv, pitchEnv, slaps };
                sample = conga909.process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                             clampf (ctrl.tone01,  0.0f, 1.0f),
                                             clampf (ctrl.punch01, 0.0f, 1.0f),
                                             clampf (ctrl.drive01, 0.0f, 1.0f),
                                             ctrl.tuneSt, ctrl.gearPitchDepth }, shared);
                break;
            }
            case Circuit::C808:
                sample = conga808Banks[static_cast<std::size_t> (route.bank)].process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                             clampf (ctrl.tone01,  0.0f, 1.0f),
                                             clampf (ctrl.punch01, 0.0f, 1.0f),
                                             clampf (ctrl.drive01, 0.0f, 1.0f),
                                             ctrl.tuneSt, ctrl.gearPitchDepth }, noise);
                break;
            case Circuit::CSyn:
                sample = syn.process (synProcessInput (ctrl));
                break;
            case Circuit::C707:
                sample = conga707.process (rom707Process (ctrl));
                break;
        }
        return sanitize (dc.process (sample));
    }

    bool isActive() const noexcept
    {
        return Conga909::isActive (ampEnv, slaps) || anyActive (conga808Banks) || conga707.isActive() || syn.isActive();
    }

private:
    void bindSyn() noexcept
    {
        syn.setProfile (synData != nullptr ? synData : &kDefaultSynCongaData, 0u);
    }

    using SlapLayer = CongaSlapLayer;

    /** Picks an idle 909 slap layer if available so overlapping flam slaps superimpose without cutting each other. */
    int claimSlap (float velGain, float velBright, const MicroVariation& microVar) noexcept
    {
        int sIdx = nextSlapIdx;
        for (int i = 0; i < static_cast<int> (slaps.size()); ++i)
        {
            if (! slaps[static_cast<std::size_t> (i)].isActive())
            {
                sIdx = i;
                break;
            }
        }
        nextSlapIdx = (sIdx + 1) % static_cast<int> (slaps.size());
        auto& sl = slaps[static_cast<std::size_t> (sIdx)];
        sl.velGain = velGain;
        sl.velBright = velBright;
        sl.microVar = microVar;
        sl.bp.reset();
        sl.env.reset();
        return sIdx;
    }

    /** Silences the engine a model change leaves behind, so its tail cannot keep the voice active. */
    void leaveEngine (Model m) noexcept
    {
        const auto route = routeOf (m);
        switch (route.circuit)
        {
            case Circuit::C909:
                // Conga909 runs on the voice's shared oscillators, envelopes and slap layers.
                conga909.reset();
                ampEnv.reset();
                pitchEnv.reset();
                bodyLp.reset();
                for (auto& s : slaps)
                    s.reset();
                nextSlapIdx = 0;
                break;
            case Circuit::C808:
                for (auto& c808 : conga808Banks)
                    c808.reset();
                break;
            case Circuit::CSyn:
                syn.reset();
                break;
            case Circuit::C707:
                conga707.reset();
                break;
        }
    }

    std::uint32_t baseSeed = 0x636f6e67u;
    std::uint32_t varState = 0x636f6e67u;

    Conga909 conga909;
    std::array<Conga808, kBanks808> conga808Banks; // one per engine on the 808 circuit (808, 606)
    Conga707 conga707;
    SynCircuit syn;
    const SynProfileData* synData = nullptr; // nullptr = the compiled profile of the slot
    Model activeModel = Model::MClub;

    PolyBlepOsc bodyOsc;
    PolyBlepOsc rimOsc;
    NoiseGen noise;
    ExpEnv ampEnv;
    ExpEnv pitchEnv;
    std::array<SlapLayer, 2> slaps {};
    int nextSlapIdx = 0;
    SvfFilter bodyLp;
    DcBlocker dc;
};

static_assert (VoiceContractCheck<CongaVoice>::value);

} // namespace reza::dsp
