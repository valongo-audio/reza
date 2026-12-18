#pragma once

// Cymbal (Crash / Ride) synthesizer voice for Reza (circuits: 909, 808, 707; the 606 plays the 808 one).
// Supports dedicated Crash mode (Slot 7, Bank A) and dedicated Ride mode (Slot 13, Bank B).
// Pure C++17 DSP (zero JUCE dependency, zero allocations, sample-rate agnostic).

#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "VoiceContract.h"
#include "../engines/909/Cymbal909.h"
#include "../engines/808/Cymbal808.h"
#include "../engines/707/Cymbal707.h"
#include "../engines/ModelCircuits.h"
#include "../engines/syn/SynVoice.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace reza::dsp
{

class CymbalVoice
{
public:
    /** Profile of this voice's slot (SYN) read from an --engine-data override; null restores the compiled one. */
    void setSynData (const SynProfileData* data) noexcept
    {
        synData = data;
        bindSyn();
    }

    explicit CymbalVoice (bool ride = false) noexcept
        : rideMode (ride), cymbal909 (ride)
    {
        for (auto& c808 : cymbal808Banks)
            c808.setRide (ride);
        cymbal707.setRide (ride);
        apply808Data();
    }

    void setRideMode (bool ride) noexcept
    {
        rideMode = ride;
        cymbal909.setRideMode (ride);
        for (auto& c808 : cymbal808Banks)
            c808.setRide (ride);
        cymbal707.setRide (ride);
        apply808Data();
        bindSyn();
    }

    /** Data of the 707 ROM this voice plays (Crash or Ride); null restores the compiled one. */
    void setCymbal707Data (const Rom707Data* engineData) noexcept
    {
        cymbal707.setData (engineData);
    }

    /** Each takes both tables and keeps the one of this voice (crash or ride, fixed by setRideMode). */
    void setCymbal909Data (const Cymbal909Data* crash, const Cymbal909Data* ride) noexcept
    {
        custom909Data = rideMode ? ride : crash;
        cymbal909.setData (custom909Data);
    }

    /** Tables of the 808 circuit for `m` (808 or 606); null restores that engine's compiled ones. */
    void setCymbal808Data (const Cymbal808Data* crash, const Cymbal808Data* ride, Model m = Model::MWarm) noexcept
    {
        const int bank = bank808 (m);
        if (bank < 0)
            return;
        crash808Data[static_cast<std::size_t> (bank)] = crash;
        ride808Data[static_cast<std::size_t> (bank)] = ride;
        apply808Data();
    }

    static constexpr float baseFreqHz (Model m, bool isRide = false) noexcept
    {
        const auto route = routeOf (m);
        switch (route.circuit)
        {
            case Circuit::C909:
                return Cymbal909::baseFreqHz (isRide); // Ride: A5
            case Circuit::C808:
                return (isRide ? kRide808Banks : kCrash808Banks)[static_cast<std::size_t> (route.bank)]->baseFreqHz;
            case Circuit::CSyn:
                return (isRide ? kDefaultSynRideData : kDefaultSynCrashData).baseHz[0];
            case Circuit::C707:
                return Cymbal707::baseFreqHz (isRide);
        }
        return Cymbal909::baseFreqHz (isRide);
    }

    void prepare (double sr, std::uint32_t seedOffset = 0u) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        baseSeed = 0xc7ba1945u ^ (seedOffset * 0x9e3779b9u) ^ (rideMode ? 0x3b8a2f71u : 0x0u);

        cymbal909.prepare (sampleRate, custom909Data);
        for (auto& c808 : cymbal808Banks)
            c808.prepare (sampleRate);
        cymbal707.prepare (sampleRate);
        bindSyn();
        syn.prepare (sampleRate, baseSeed);
        dc.prepare (sampleRate);
        reset();
    }

    void reset() noexcept
    {
        noise.seed (baseSeed);
        cymbal909.reset();
        for (auto& c808 : cymbal808Banks)
            c808.reset();
        cymbal707.reset();
        syn.reset();
        activeModel = Model::MClub;
        dc.reset();
        varState = baseSeed ^ 0x85ebca6bu;
    }

    void trigger (float velocity01, const VoiceControl& ctrl) noexcept
    {
        // The engine of the hit, not the live `model`, runs until the next hit.
        if (ctrl.model != activeModel)
        {
            cymbal909.reset();
            for (auto& c808 : cymbal808Banks)
                c808.reset();
            cymbal707.reset();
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
                cymbal909.trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                     clampf (ctrl.tone01,  0.0f, 1.0f),
                                     clampf (ctrl.punch01, 0.0f, 1.0f),
                                     velGain, velBright, velDecScale,
                                     microVar.attackScale, microVar.decayScale,
                                     microVar.filterScale, microVar.pitchRatio });
                break;
            case Circuit::C808:
                cymbal808Banks[static_cast<std::size_t> (route.bank)].trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                     clampf (ctrl.punch01, 0.0f, 1.0f),
                                     velGain, velBright, velDecScale,
                                     microVar.decayScale, microVar.filterScale, microVar.pitchRatio,
                                     microVar.phaseOffset });
                break;
            case Circuit::CSyn:
                syn.trigger (synTriggerInput (ctrl, velGain, velBright, microVar));
                break;
            case Circuit::C707:
                cymbal707.trigger (rom707Trigger (ctrl, velGain, velBright, microVar));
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
                sample = cymbal909.process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                              clampf (ctrl.tone01,  0.0f, 1.0f),
                                              clampf (ctrl.punch01, 0.0f, 1.0f),
                                              clampf (ctrl.drive01, 0.0f, 1.0f),
                                              ctrl.tuneSt }, noise);
                break;
            case Circuit::C808:
                sample = cymbal808Banks[static_cast<std::size_t> (route.bank)].process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                              clampf (ctrl.tone01,  0.0f, 1.0f),
                                              clampf (ctrl.punch01, 0.0f, 1.0f),
                                              clampf (ctrl.drive01, 0.0f, 1.0f),
                                              ctrl.tuneSt }, noise);
                break;
            case Circuit::CSyn:
                sample = syn.process (synProcessInput (ctrl));
                break;
            case Circuit::C707:
                sample = cymbal707.process (rom707Process (ctrl));
                break;
        }
        return sanitize (dc.process (sample));
    }

    bool isActive() const noexcept
    {
        return cymbal909.isActive() || anyActive (cymbal808Banks) || cymbal707.isActive() || syn.isActive();
    }

private:
    void bindSyn() noexcept
    {
        syn.setProfile (synData != nullptr ? synData : (rideMode ? &kDefaultSynRideData : &kDefaultSynCrashData), 0u);
    }

    /** Each 808-circuit bank plays its crash or ride table (custom, or that engine's compiled one). */
    void apply808Data() noexcept
    {
        for (std::size_t b = 0; b < cymbal808Banks.size(); ++b)
        {
            const Cymbal808Data* custom = rideMode ? ride808Data[b] : crash808Data[b];
            cymbal808Banks[b].setData (custom != nullptr ? custom : (rideMode ? kRide808Banks[b] : kCrash808Banks[b]));
        }
    }

    bool rideMode = false;
    std::uint32_t baseSeed = 0xc7ba1945u;
    std::uint32_t varState = 0xc7ba1945u;
    NoiseGen noise;
    DcBlocker dc;
    const Cymbal909Data* custom909Data = nullptr; // nullptr = compiled crash/ride
    Cymbal909 cymbal909;
    std::array<const Cymbal808Data*, kBanks808> crash808Data {}; // nullptr = compiled, per 808-circuit bank
    std::array<const Cymbal808Data*, kBanks808> ride808Data {};
    std::array<Cymbal808, kBanks808> cymbal808Banks; // one per engine on the 808 circuit (808, 606)
    Cymbal707 cymbal707;
    SynCircuit syn;
    const SynProfileData* synData = nullptr; // nullptr = the compiled profile of the slot
    Model activeModel = Model::MClub;
};

static_assert (VoiceContractCheck<CymbalVoice>::value);

} // namespace reza::dsp
