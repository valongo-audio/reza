#pragma once

// Percussion / Cowbell / Rimshot synthesizer voice for Reza (circuits: 909, 808, 707; the 606 plays the 808 one).
// Supports dedicated Rimshot mode (Slot 6, Bank A) and dedicated Cowbell mode (Slot 12, Bank B).
// Pure C++17 DSP (zero JUCE dependency, zero allocations, sample-rate agnostic).

#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "VoiceContract.h"
#include "../engines/909/Cowbell909.h"
#include "../engines/909/Rim909.h"
#include "../engines/808/Rim808.h"
#include "../engines/808/Cowbell808.h"
#include "../engines/707/Rim707.h"
#include "../engines/707/Cowbell707.h"
#include "../engines/ModelCircuits.h"
#include "../engines/syn/SynVoice.h"

#include <cstdint>

namespace reza::dsp
{

class PercVoice
{
public:
    /** Profile of this voice's slot (SYN) read from an --engine-data override; null restores the compiled one. */
    void setSynData (const SynProfileData* data) noexcept
    {
        synData = data;
        bindSyn();
    }

    explicit PercVoice (bool cowbell = false) noexcept
        : cowbellMode (cowbell)
    {
        initBanks (rim808Banks, kRim808Banks);
        initBanks (cowbell808Banks, kCowbell808Banks);
    }

    void setCowbellMode (bool cowbell) noexcept
    {
        cowbellMode = cowbell;
        bindSyn();
    }

    void setRim909Data (const Rim909Data* engineData) noexcept
    {
        rim909.setData (engineData);
    }

    const Rim909Data* getRim909Data() const noexcept
    {
        return rim909.getData();
    }

    void setRim808Data (const Rim808Data* engineData, Model m = Model::MWarm) noexcept
    {
        setBankData (rim808Banks, kRim808Banks, bank808 (m), engineData);
    }

    void setCowbell808Data (const Cowbell808Data* engineData, Model m = Model::MWarm) noexcept
    {
        setBankData (cowbell808Banks, kCowbell808Banks, bank808 (m), engineData);
    }

    void setRim707Data (const Rom707Data* engineData) noexcept
    {
        rim707.setData (engineData);
    }

    void setCowbell707Data (const Rom707Data* engineData) noexcept
    {
        cowbell707.setData (engineData);
    }

    static constexpr float baseFreqHz (Model m, bool isCowbell = false) noexcept
    {
        const auto route = routeOf (m);
        switch (route.circuit)
        {
            case Circuit::C909:
                return isCowbell ? Cowbell909::baseFreqHz() : Rim909::baseFreqHz(); // D5, A#4
            case Circuit::C808:
                return isCowbell ? kCowbell808Banks[static_cast<std::size_t> (route.bank)]->lowHz : kRim808Banks[static_cast<std::size_t> (route.bank)]->baseFreqHz;
            case Circuit::CSyn:
                return (isCowbell ? kDefaultSynCowbellData : kDefaultSynRimData).baseHz[0];
            case Circuit::C707:
                return isCowbell ? Cowbell707::baseFreqHz() : Rim707::baseFreqHz();
        }
        return isCowbell ? Cowbell909::baseFreqHz() : Rim909::baseFreqHz();
    }

    void prepare (double sr, std::uint32_t seedOffset = 0u) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        baseSeed = 0x93c1e751u ^ (seedOffset * 0x9e3779b9u) ^ (cowbellMode ? 0x5c3a91e7u : 0x0u);

        osc1.prepare (sampleRate);
        osc2.prepare (sampleRate);
        osc3.prepare (sampleRate);
        mainEnv.prepare (sampleRate);
        snapEnv.prepare (sampleRate);
        pitchEnv.prepare (sampleRate);
        bp1.prepare (sampleRate);
        bp2.prepare (sampleRate);
        rim909.prepare (sampleRate, rim909.getData());
        for (auto& c808 : rim808Banks)
            c808.prepare (sampleRate);
        for (auto& c808 : cowbell808Banks)
            c808.prepare (sampleRate);
        rim707.prepare (sampleRate);
        cowbell707.prepare (sampleRate);
        bindSyn();
        syn.prepare (sampleRate, baseSeed);
        dc.prepare (sampleRate);
        reset();
    }

    void reset() noexcept
    {
        osc1.reset (0.0f);
        osc2.reset (0.23f);
        osc3.reset (0.47f);
        noise.seed (baseSeed);
        mainEnv.reset();
        snapEnv.reset();
        pitchEnv.reset();
        bp1.reset();
        bp2.reset();
        cowbell909.reset();
        rim909.reset();
        for (auto& c808 : rim808Banks)
            c808.reset();
        for (auto& c808 : cowbell808Banks)
            c808.reset();
        rim707.reset();
        cowbell707.reset();
        syn.reset();
        activeModel = Model::MClub;
        dc.reset();
        varState = baseSeed ^ 0x41c64e6du;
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
                if (cowbellMode)
                {
                    Cowbell909::Shared shared { osc1, osc2, osc3, bp1, bp2, mainEnv, snapEnv, pitchEnv };
                    cowbell909.trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                          clampf (ctrl.punch01, 0.0f, 1.0f),
                                          ctrl.gearPitchTime,
                                          velGain, velBright, velDecScale,
                                          microVar.attackScale, microVar.decayScale,
                                          microVar.filterScale, microVar.pitchRatio }, shared);
                }
                else
                {
                    rim909.trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                      clampf (ctrl.tone01,  0.0f, 1.0f),
                                      clampf (ctrl.punch01, 0.0f, 1.0f),
                                      velGain, velBright, velDecScale,
                                      microVar.attackScale, microVar.decayScale,
                                      microVar.filterScale, microVar.pitchRatio });
                }
                break;
            case Circuit::C808:
                if (cowbellMode)
                {
                    cowbell808Banks[static_cast<std::size_t> (route.bank)].trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                          clampf (ctrl.tone01,  0.0f, 1.0f),
                                          clampf (ctrl.punch01, 0.0f, 1.0f),
                                          ctrl.gearPitchTime,
                                          velGain, velBright, velDecScale,
                                          velocityAttackMs (velBright, 0.22f, 1.45f) * microVar.attackScale,
                                          velocityAttackMs (velBright, 0.16f, 1.15f) * microVar.attackScale,
                                          microVar.decayScale, microVar.filterScale, microVar.pitchRatio,
                                          cowbell808Banks[static_cast<std::size_t> (route.bank)].isRinging() });
                }
                else
                {
                    rim808Banks[static_cast<std::size_t> (route.bank)].trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                      clampf (ctrl.punch01, 0.0f, 1.0f),
                                      ctrl.gearPitchTime,
                                      velGain, velBright, velDecScale,
                                      velocityAttackMs (velBright, 0.18f, 1.35f) * microVar.attackScale,
                                      velocityAttackMs (velBright, 0.14f, 1.10f) * microVar.attackScale,
                                      microVar.decayScale, microVar.filterScale, microVar.pitchRatio });
                }
                break;
            case Circuit::CSyn:
                syn.trigger (synTriggerInput (ctrl, velGain, velBright, microVar));
                break;
            case Circuit::C707:
                if (cowbellMode)
                    cowbell707.trigger (rom707Trigger (ctrl, velGain, velBright, microVar));
                else
                    rim707.trigger (rom707Trigger (ctrl, velGain, velBright, microVar));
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
                if (cowbellMode)
                {
                    Cowbell909::Shared shared { osc1, osc2, osc3, bp1, bp2, mainEnv, snapEnv, pitchEnv };
                    sample = cowbell909.process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                                   clampf (ctrl.tone01,  0.0f, 1.0f),
                                                   clampf (ctrl.punch01, 0.0f, 1.0f),
                                                   clampf (ctrl.drive01, 0.0f, 1.0f),
                                                   ctrl.tuneSt }, shared);
                }
                else
                {
                    sample = rim909.process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                               clampf (ctrl.tone01,  0.0f, 1.0f),
                                               clampf (ctrl.punch01, 0.0f, 1.0f),
                                               clampf (ctrl.drive01, 0.0f, 1.0f),
                                               ctrl.tuneSt }, noise);
                }
                break;
            case Circuit::C808:
            {
                const float decay = clampf (ctrl.decay01, 0.0f, 1.0f);
                const float tone  = clampf (ctrl.tone01,  0.0f, 1.0f);
                const float punch = clampf (ctrl.punch01, 0.0f, 1.0f);
                const float drive = clampf (ctrl.drive01, 0.0f, 1.0f);
                sample = cowbellMode ? cowbell808Banks[static_cast<std::size_t> (route.bank)].process ({ decay, tone, punch, drive, ctrl.tuneSt })
                                     : rim808Banks[static_cast<std::size_t> (route.bank)].process ({ decay, tone, punch, drive, ctrl.tuneSt }, noise);
                break;
            }
            case Circuit::CSyn:
                sample = syn.process (synProcessInput (ctrl));
                break;
            case Circuit::C707:
                sample = cowbellMode ? cowbell707.process (rom707Process (ctrl)) : rim707.process (rom707Process (ctrl));
                break;
        }
        return sanitize (dc.process (sample));
    }

    bool isActive() const noexcept
    {
        if (cowbellMode)
            return Cowbell909::isActive (mainEnv, snapEnv) || anyActive (cowbell808Banks) || cowbell707.isActive() || syn.isActive();
        return rim909.isActive() || anyActive (rim808Banks) || rim707.isActive() || syn.isActive();
    }

private:
    void bindSyn() noexcept
    {
        syn.setProfile (synData != nullptr ? synData : (cowbellMode ? &kDefaultSynCowbellData : &kDefaultSynRimData), 0u);
    }

    /** Silences the engine a model change leaves behind, so its tail cannot keep the voice active. */
    void leaveEngine (Model m) noexcept
    {
        const auto route = routeOf (m);
        switch (route.circuit)
        {
            case Circuit::C909:
                // Cowbell909 runs on the voice's shared oscillators, filters and envelopes.
                mainEnv.reset();
                snapEnv.reset();
                pitchEnv.reset();
                cowbell909.reset();
                rim909.reset();
                break;
            case Circuit::C808:
                for (auto& c808 : rim808Banks)
                    c808.reset();
                for (auto& c808 : cowbell808Banks)
                    c808.reset();
                break;
            case Circuit::CSyn:
                syn.reset();
                break;
            case Circuit::C707:
                rim707.reset();
                cowbell707.reset();
                break;
        }
    }

    bool cowbellMode = false;
    std::uint32_t baseSeed = 0x93c1e751u;
    std::uint32_t varState = 0x93c1e751u;

    PolyBlepOsc osc1;
    PolyBlepOsc osc2;
    PolyBlepOsc osc3;
    NoiseGen noise;
    ExpEnv mainEnv;
    ExpEnv snapEnv;
    ExpEnv pitchEnv;
    SvfFilter bp1;
    SvfFilter bp2;
    Cowbell909 cowbell909;
    Rim909 rim909;
    std::array<Rim808, kBanks808> rim808Banks; // one per engine on the 808 circuit (808, 606)
    std::array<Cowbell808, kBanks808> cowbell808Banks; // one per engine on the 808 circuit (808, 606)
    Rim707 rim707;
    Cowbell707 cowbell707;
    SynCircuit syn;
    const SynProfileData* synData = nullptr; // nullptr = the compiled profile of the slot
    Model activeModel = Model::MClub;
    DcBlocker dc;
};

static_assert (VoiceContractCheck<PercVoice>::value);

} // namespace reza::dsp
