#pragma once

// Handclap synthesizer voice (circuits: 909, 808, 707; the 606 plays the 808 one).
// Pure C++17 DSP, zero JUCE dependency, zero allocations in audio path.

#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "VoiceContract.h"
#include "../engines/909/Clap909.h"
#include "../engines/808/Clap808.h"
#include "../engines/707/Clap707.h"
#include "../engines/ModelCircuits.h"
#include "../engines/syn/SynVoice.h"

#include <cstdint>

namespace reza::dsp
{

class ClapVoice
{
public:
    /** Profile of this voice's slot (SYN) read from an --engine-data override; null restores the compiled one. */
    void setSynData (const SynProfileData* data) noexcept
    {
        synData = data;
        bindSyn();
    }

    ClapVoice() noexcept { initBanks (clap808Banks, kClap808Banks); }

    void setClap808Data (const Clap808Data* engineData, Model m = Model::MWarm) noexcept
    {
        setBankData (clap808Banks, kClap808Banks, bank808 (m), engineData);
    }

    void setClap707Data (const Rom707Data* engineData) noexcept
    {
        clap707.setData (engineData);
    }

    static constexpr float baseFreqHz (Model m) noexcept
    {
        const auto route = routeOf (m);
        switch (route.circuit)
        {
            case Circuit::C909:
                return Clap909::baseFreqHz();
            case Circuit::C808:
                return kClap808Banks[static_cast<std::size_t> (route.bank)]->baseFreqHz;
            case Circuit::CSyn:
                return kDefaultSynClapData.baseHz[0];
            case Circuit::C707:
                return Clap707::baseFreqHz();
        }
        return Clap909::baseFreqHz();
    }

    void setClap909Data (const Clap909Data* engineData) noexcept
    {
        clap909.setData (engineData);
    }

    const Clap909Data* getClap909Data() const noexcept
    {
        return clap909.getData();
    }

    void prepare (double sr, std::uint32_t seedOffset = 0u) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        baseSeed = 0x434c4150u ^ (seedOffset * 2654435761u);

        bindSyn();

        syn.prepare (sampleRate, baseSeed);

        dcBlocker.prepare (sampleRate);
        clap909.prepare (sampleRate, clap909.getData());
        for (auto& c808 : clap808Banks)
            c808.prepare (sampleRate);
        clap707.prepare (sampleRate);

        reset();
    }

    void reset() noexcept
    {
        noise.seed (baseSeed);
        dcBlocker.reset();
        clap909.reset();
        for (auto& c808 : clap808Banks)
            c808.reset();
        clap707.reset();
        syn.reset();
        activeModel = Model::MClub;
        varState = baseSeed ^ 0x9e3779b9u;
    }

    void trigger (float velocity01, const VoiceControl& ctrl) noexcept
    {
        // The engine of the hit, not the live `model`, runs until the next hit.
        if (ctrl.model != activeModel)
        {
            clap909.reset();
            for (auto& c808 : clap808Banks)
                c808.reset();
            clap707.reset();
            syn.reset();
        }
        activeModel = ctrl.model;

        const float velAmp = velocityGain (velocity01, ctrl.gearVelCurve);
        const float velBright = velocityBright (velocity01, ctrl.gearVelCurve);
        const float velDecScale = velocityDecayScale (velocity01);
        const MicroVariation microVar = nextMicroVariation (varState, ctrl.humanize01, ctrl.humanizeHand);
        // Velocity-softened attack on ghost notes.
        const float burstAttMs = velocityAttackMs (velBright, 0.22f, 1.40f) * microVar.attackScale;

        const float decay = clampf (ctrl.decay01, 0.0f, 1.0f);
        const float punch = clampf (ctrl.punch01, 0.0f, 1.0f);

        // No `default`: -Wswitch flags a new circuit that lacks its case.
        const auto route = routeOf (activeModel);
        switch (route.circuit)
        {
            case Circuit::C909:
                clap909.trigger ({ decay, clampf (ctrl.tone01, 0.0f, 1.0f), punch, ctrl.tuneSt,
                                   velAmp, velBright, velDecScale, burstAttMs,
                                   microVar.decayScale, microVar.filterScale, microVar.pitchRatio });
                break;
            case Circuit::C808:
                clap808Banks[static_cast<std::size_t> (route.bank)].trigger ({ decay, clampf (ctrl.tone01, 0.0f, 1.0f), punch, ctrl.tuneSt,
                                   velAmp, velBright, velDecScale, burstAttMs,
                                   microVar.decayScale, microVar.filterScale, microVar.pitchRatio });
                break;
            case Circuit::CSyn:
                syn.trigger (synTriggerInput (ctrl, velAmp, velBright, microVar));
                break;
            case Circuit::C707:
                clap707.trigger (rom707Trigger (ctrl, velAmp, velBright, microVar));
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
                sample = clap909.process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                            clampf (ctrl.tone01,  0.0f, 1.0f),
                                            clampf (ctrl.punch01, 0.0f, 1.0f),
                                            clampf (ctrl.drive01, 0.0f, 1.0f),
                                            ctrl.tuneSt },
                                          noise);
                break;
            case Circuit::C808:
                sample = clap808Banks[static_cast<std::size_t> (route.bank)].process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                            clampf (ctrl.tone01,  0.0f, 1.0f),
                                            clampf (ctrl.punch01, 0.0f, 1.0f),
                                            clampf (ctrl.drive01, 0.0f, 1.0f),
                                            ctrl.tuneSt },
                                          noise);
                break;
            case Circuit::CSyn:
                sample = syn.process (synProcessInput (ctrl));
                break;
            case Circuit::C707:
                sample = clap707.process (rom707Process (ctrl));
                break;
        }
        return sanitize (dcBlocker.process (sample));
    }

    bool isActive() const noexcept
    {
        return clap909.isActive() || anyActive (clap808Banks) || clap707.isActive() || syn.isActive();
    }

private:
    void bindSyn() noexcept
    {
        syn.setProfile (synData != nullptr ? synData : &kDefaultSynClapData, 0u);
    }

    std::uint32_t baseSeed = 0x434c4150u;
    std::uint32_t varState = 0x434c4150u;
    NoiseGen noise;
    DcBlocker dcBlocker;
    Clap909 clap909;
    std::array<Clap808, kBanks808> clap808Banks; // one per engine on the 808 circuit (808, 606)
    Clap707 clap707;
    SynCircuit syn;
    const SynProfileData* synData = nullptr; // nullptr = the compiled profile of the slot
    Model activeModel = Model::MClub;
};

static_assert (VoiceContractCheck<ClapVoice>::value);

} // namespace reza::dsp
