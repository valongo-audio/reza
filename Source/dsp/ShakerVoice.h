#pragma once

// Shaker / Maracas synthesizer voice for Reza (Slot 14, Bank B; engine: 909).
// Pure C++17 DSP (zero JUCE dependency, zero allocations, sample-rate agnostic).

#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "VoiceContract.h"
#include "../engines/909/Shaker909.h"
#include "../engines/808/Shaker808.h"
#include "../engines/707/Shaker707.h"
#include "../engines/ModelCircuits.h"
#include "../engines/syn/SynVoice.h"

#include <cstdint>

namespace reza::dsp
{

class ShakerVoice
{
public:
    /** Profile of this voice's slot (SYN) read from an --engine-data override; null restores the compiled one. */
    void setSynData (const SynProfileData* data) noexcept
    {
        synData = data;
        bindSyn();
    }

    ShakerVoice() noexcept { initBanks (shaker808Banks, kShaker808Banks); }

    void setShaker808Data (const Shaker808Data* engineData, Model m = Model::MWarm) noexcept
    {
        setBankData (shaker808Banks, kShaker808Banks, bank808 (m), engineData);
    }

    void setShaker707Data (const Rom707Data* engineData) noexcept
    {
        shaker707.setData (engineData);
    }

    static constexpr float baseFreqHz (Model m) noexcept
    {
        const auto route = routeOf (m);
        switch (route.circuit)
        {
            case Circuit::C909:
                return Shaker909::baseFreqHz();
            case Circuit::C808:
                return kShaker808Banks[static_cast<std::size_t> (route.bank)]->baseFreqHz;
            case Circuit::CSyn:
                return kDefaultSynShakerData.baseHz[0];
            case Circuit::C707:
                return Shaker707::baseFreqHz();
        }
        return Shaker909::baseFreqHz();
    }

    void prepare (double sr, std::uint32_t seedOffset = 0u) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        baseSeed = 0x7368616bu ^ (seedOffset * 0x9e3779b9u);

        shaker909.prepare (sampleRate, baseSeed);
        for (auto& c808 : shaker808Banks)
            c808.prepare (sampleRate, baseSeed);
        shaker707.prepare (sampleRate);
        ampEnv.prepare (sampleRate);
        accentEnv.prepare (sampleRate);
        bpFilter.prepare (sampleRate);
        hpFilter.prepare (sampleRate);
        bindSyn();
        syn.prepare (sampleRate, baseSeed);
        dc.prepare (sampleRate);
        reset();
    }

    void reset() noexcept
    {
        shaker909.reset();
        for (auto& c808 : shaker808Banks)
            c808.reset();
        shaker707.reset();
        syn.reset();
        activeModel = Model::MClub;
        ampEnv.reset();
        accentEnv.reset();
        bpFilter.reset();
        hpFilter.reset();
        dc.reset();
        varState = baseSeed ^ 0x94d049bbu;
    }

    void trigger (float velocity01, const VoiceControl& ctrl) noexcept
    {
        // The engine of the hit, not the live `model`, runs until the next hit.
        if (ctrl.model != activeModel)
        {
            // Shaker909 runs on the voice's shared filters and envelopes.
            shaker909.reset();
            ampEnv.reset();
            accentEnv.reset();
            for (auto& c808 : shaker808Banks)
                c808.reset();
            shaker707.reset();
            syn.reset();
        }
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
                Shaker909::Shared shared { bpFilter, hpFilter, ampEnv, accentEnv };
                shaker909.trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                     clampf (ctrl.tone01,  0.0f, 1.0f),
                                     clampf (ctrl.punch01, 0.0f, 1.0f),
                                     velGain, velBright, velDecScale,
                                     microVar.decayScale, microVar.filterScale,
                                     microVar.pitchRatio }, shared);
                break;
            }
            case Circuit::C808:
                shaker808Banks[static_cast<std::size_t> (route.bank)].trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                     clampf (ctrl.tone01,  0.0f, 1.0f),
                                     clampf (ctrl.punch01, 0.0f, 1.0f),
                                     velGain, velBright, velDecScale,
                                     microVar.attackScale, microVar.decayScale,
                                     microVar.filterScale, microVar.pitchRatio });
                break;
            case Circuit::CSyn:
                syn.trigger (synTriggerInput (ctrl, velGain, velBright, microVar));
                break;
            case Circuit::C707:
                shaker707.trigger (rom707Trigger (ctrl, velGain, velBright, microVar));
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
                Shaker909::Shared shared { bpFilter, hpFilter, ampEnv, accentEnv };
                sample = shaker909.process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                              clampf (ctrl.tone01,  0.0f, 1.0f),
                                              clampf (ctrl.punch01, 0.0f, 1.0f),
                                              clampf (ctrl.drive01, 0.0f, 1.0f),
                                              ctrl.tuneSt }, shared);
                break;
            }
            case Circuit::C808:
                sample = shaker808Banks[static_cast<std::size_t> (route.bank)].process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                              clampf (ctrl.tone01,  0.0f, 1.0f),
                                              clampf (ctrl.drive01, 0.0f, 1.0f),
                                              ctrl.tuneSt });
                break;
            case Circuit::CSyn:
                sample = syn.process (synProcessInput (ctrl));
                break;
            case Circuit::C707:
                sample = shaker707.process (rom707Process (ctrl));
                break;
        }
        return sanitize (dc.process (sample));
    }

    bool isActive() const noexcept
    {
        return Shaker909::isActive (ampEnv, accentEnv) || anyActive (shaker808Banks) || shaker707.isActive() || syn.isActive();
    }

private:
    void bindSyn() noexcept
    {
        syn.setProfile (synData != nullptr ? synData : &kDefaultSynShakerData, 0u);
    }

    std::uint32_t baseSeed = 0x7368616bu;
    std::uint32_t varState = 0x7368616bu;

    Shaker909 shaker909;
    std::array<Shaker808, kBanks808> shaker808Banks; // one per engine on the 808 circuit (808, 606)
    Shaker707 shaker707;
    SynCircuit syn;
    const SynProfileData* synData = nullptr; // nullptr = the compiled profile of the slot
    Model activeModel = Model::MClub;

    ExpEnv ampEnv;
    ExpEnv accentEnv;
    SvfFilter bpFilter;
    SvfFilter hpFilter;
    DcBlocker dc;
};

static_assert (VoiceContractCheck<ShakerVoice>::value);

} // namespace reza::dsp
