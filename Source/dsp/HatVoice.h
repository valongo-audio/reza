#pragma once

// Hi-Hat synthesizer voice (Closed Hat and Open Hat; circuits: 909, 808, 707; the 606 plays the 808 one).
// Pure C++17 DSP (zero JUCE dependency, zero allocations, sample-rate agnostic).

#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "VoiceContract.h"
#include "../engines/909/Hat909.h"
#include "../engines/808/Hat808.h"
#include "../engines/707/Hat707.h"
#include "../engines/ModelCircuits.h"
#include "../engines/syn/SynVoice.h"

#include <cstdint>

namespace reza::dsp
{

class HatVoice
{
public:
    /** Profile of this voice's slot (SYN) read from an --engine-data override; null restores the compiled one. */
    void setSynData (const SynProfileData* data) noexcept
    {
        synData = data;
        bindSyn();
    }

    explicit HatVoice (bool open = false) noexcept
        : openHat (open), hat909 (open)
    {
        for (auto& h : hat808Banks)
            h.setOpen (open);
        hat707.setOpen (open);
        initBanks (hat808Banks, kHat808Banks);
    }

    void setOpen (bool open) noexcept
    {
        openHat = open;
        hat909.setOpen (open);
        for (auto& c808 : hat808Banks)
            c808.setOpen (open);
        hat707.setOpen (open);
        bindSyn();
    }

    /** Data of the 707 ROM this voice plays (CH or OH); null restores the compiled one. */
    void setHat707Data (const Rom707Data* engineData) noexcept
    {
        hat707.setData (engineData);
    }

    void setHat909Data (const Hat909Data* engineData) noexcept
    {
        hat909.setData (engineData);
    }

    void setHat808Data (const Hat808Data* engineData, Model m = Model::MWarm) noexcept
    {
        setBankData (hat808Banks, kHat808Banks, bank808 (m), engineData);
    }

    static constexpr float baseFreqHz (Model m, bool isOpen = false) noexcept
    {
        const auto route = routeOf (m);
        switch (route.circuit)
        {
            case Circuit::C909:
                return Hat909::baseFreqHz();
            case Circuit::C808:
                return kHat808Banks[static_cast<std::size_t> (route.bank)]->baseFreqHz;
            case Circuit::CSyn:
                return (isOpen ? kDefaultSynOhData : kDefaultSynChData).baseHz[0];
            case Circuit::C707:
                return Hat707::baseFreqHz (isOpen);
        }
        return Hat909::baseFreqHz();
    }

    void prepare (double sr, std::uint32_t seedOffset = 0u) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        baseSeed = 0x51a7f319u ^ (seedOffset * 0x9e3779b9u) ^ (openHat ? 0x243f6a88u : 0x0u);

        hat909.prepare (sampleRate, hat909.getData());
        for (auto& c808 : hat808Banks)
            c808.prepare (sampleRate);
        hat707.prepare (sampleRate);
        bindSyn();
        syn.prepare (sampleRate, baseSeed);
        dc.prepare (sampleRate);
        reset();
    }

    void reset() noexcept
    {
        noise.seed (baseSeed);
        hat909.reset();
        for (auto& c808 : hat808Banks)
            c808.reset();
        hat707.reset();
        syn.reset();
        activeModel = Model::MClub;
        dc.reset();
        varState = baseSeed ^ 0x7f4a7c15u;
    }

    void trigger (float velocity01, const VoiceControl& ctrl) noexcept
    {
        // The engine of the hit, not the live `model`, runs until the next hit.
        if (ctrl.model != activeModel)
        {
            hat909.reset();
            for (auto& c808 : hat808Banks)
                c808.reset();
            hat707.reset();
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
                hat909.trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                  clampf (ctrl.tone01,  0.0f, 1.0f),
                                  clampf (ctrl.punch01, 0.0f, 1.0f),
                                  velGain, velBright, velDecScale,
                                  microVar.attackScale, microVar.decayScale,
                                  microVar.filterScale, microVar.pitchRatio });
                break;
            case Circuit::C808:
            {
                const float punch = clampf (ctrl.punch01, 0.0f, 1.0f);
                // Soften the attack on ghost notes (~0.20 ms accent -> ~1.4 ms ghost) + L/R hand feel.
                const float attMs = (velocityAttackMs (velBright, 0.20f, 1.45f) + (1.0f - punch) * 0.40f) * microVar.attackScale;
                const float clkAttMs = velocityAttackMs (velBright, 0.14f, 1.05f) * microVar.attackScale;
                hat808Banks[static_cast<std::size_t> (route.bank)].trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                  clampf (ctrl.tone01,  0.0f, 1.0f),
                                  punch,
                                  velGain, velBright, velDecScale,
                                  attMs, clkAttMs, microVar.decayScale,
                                  microVar.filterScale, microVar.pitchRatio });
                break;
            }
            case Circuit::CSyn:
                syn.trigger (synTriggerInput (ctrl, velGain, velBright, microVar));
                break;
            case Circuit::C707:
                hat707.trigger (rom707Trigger (ctrl, velGain, velBright, microVar));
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
                sample = hat909.process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                           clampf (ctrl.tone01,  0.0f, 1.0f),
                                           clampf (ctrl.punch01, 0.0f, 1.0f),
                                           clampf (ctrl.drive01, 0.0f, 1.0f),
                                           ctrl.tuneSt }, noise);
                break;
            case Circuit::C808:
                sample = hat808Banks[static_cast<std::size_t> (route.bank)].process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                           clampf (ctrl.tone01,  0.0f, 1.0f),
                                           clampf (ctrl.punch01, 0.0f, 1.0f),
                                           clampf (ctrl.drive01, 0.0f, 1.0f),
                                           ctrl.tuneSt }, noise);
                break;
            case Circuit::CSyn:
                sample = syn.process (synProcessInput (ctrl));
                break;
            case Circuit::C707:
                sample = hat707.process (rom707Process (ctrl));
                break;
        }
        return sanitize (dc.process (sample));
    }

    bool isActive() const noexcept
    {
        return hat909.isActive() || anyActive (hat808Banks) || hat707.isActive() || syn.isActive();
    }

private:
    void bindSyn() noexcept
    {
        syn.setProfile (synData != nullptr ? synData : (openHat ? &kDefaultSynOhData : &kDefaultSynChData), 0u);
    }

    bool openHat = false;
    std::uint32_t baseSeed = 0x51a7f319u;
    std::uint32_t varState = 0x51a7f319u;
    NoiseGen noise;
    DcBlocker dc;
    Hat909 hat909;
    std::array<Hat808, kBanks808> hat808Banks; // one per engine on the 808 circuit (808, 606)
    Hat707 hat707;
    SynCircuit syn;
    const SynProfileData* synData = nullptr; // nullptr = the compiled profile of the slot
    Model activeModel = Model::MClub;
};

static_assert (VoiceContractCheck<HatVoice>::value);

} // namespace reza::dsp
