#pragma once

// Tom synthesizer voice for Reza (circuits: 909, 808, 707; the 606 plays the 808 one).
// Pure C++17 DSP (zero JUCE dependency, zero allocations, sample-rate agnostic).

#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "VoiceContract.h"
#include "../engines/909/Tom909.h"
#include "../engines/808/Tom808.h"
#include "../engines/707/Tom707.h"
#include "../engines/ModelCircuits.h"
#include "../engines/syn/SynVoice.h"

#include <cstdint>

namespace reza::dsp
{

/** The three toms are one voice: only the values that depend on the register change. */
enum class TomRegister : std::uint8_t
{
    Low,
    Mid,
    High
};

class TomVoice
{
public:
    /** Profile of this voice's slot (SYN) read from an --engine-data override; null restores the compiled one. */
    void setSynData (const SynProfileData* data) noexcept
    {
        synData = data;
        bindSyn();
    }

    explicit TomVoice (TomRegister tomRegister = TomRegister::Low) noexcept
        : reg (tomRegister)
    {
        tom909.setRegister (static_cast<int> (tomRegister));
        for (auto& c808 : tom808Banks)
            c808.setRegister (static_cast<int> (tomRegister));
        tom707.setRegister (static_cast<int> (tomRegister));
        initBanks (tom808Banks, kTom808Banks);
    }

    /** Set it before prepare(): the seed depends on the register. */
    void setRegister (TomRegister tomRegister) noexcept
    {
        reg = tomRegister;
        tom909.setRegister (static_cast<int> (tomRegister));
        for (auto& c808 : tom808Banks)
            c808.setRegister (static_cast<int> (tomRegister));
        tom707.setRegister (static_cast<int> (tomRegister));
        bindSyn();
    }

    TomRegister getRegister() const noexcept
    {
        return reg;
    }

    void setTom909Data (const Tom909Data* engineData) noexcept
    {
        tom909.setData (engineData);
    }

    const Tom909Data* getTom909Data() const noexcept
    {
        return tom909.getData();
    }

    /** Data of the 707 ROM this voice plays (Low, Mid or High Tom); null restores the compiled one. */
    void setTom707Data (const Rom707Data* engineData) noexcept
    {
        tom707.setData (engineData);
    }

    /** Pitch with Tune 0 and the pitch envelope at rest. */
    void setTom808Data (const Tom808Data* engineData, Model m = Model::MWarm) noexcept
    {
        setBankData (tom808Banks, kTom808Banks, bank808 (m), engineData);
    }

    static constexpr float baseFreqHz (Model m, TomRegister tomRegister) noexcept
    {
        const int regIndex = static_cast<int> (tomRegister); // A#2, D3, F3
        const auto route = routeOf (m);
        switch (route.circuit)
        {
            case Circuit::C909:
                return Tom909::baseFreqHz (regIndex);
            case Circuit::C808:
                return kTom808Banks[static_cast<std::size_t> (route.bank)]->baseFreqHz[static_cast<std::size_t> (regIndex)];
            case Circuit::CSyn:
                return kDefaultSynTomData.baseHz[static_cast<std::size_t> (regIndex)];
            case Circuit::C707:
                return Tom707::baseFreqHz (regIndex);
        }
        return Tom909::baseFreqHz (regIndex);
    }

    void prepare (double sr, std::uint32_t seedOffset = 0u) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        baseSeed = 0x70a1c423u ^ (seedOffset * 0x9e3779b9u) ^ seedMask();

        tom909.prepare (sampleRate, static_cast<int> (reg), tom909.getData());
        for (auto& c808 : tom808Banks)
            c808.prepare (sampleRate, static_cast<int> (reg));
        tom707.prepare (sampleRate);
        bindSyn();
        syn.prepare (sampleRate, baseSeed);
        dc.prepare (sampleRate);
        reset();
    }

    void reset() noexcept
    {
        noise.seed (baseSeed);
        tom909.reset();
        for (auto& c808 : tom808Banks)
            c808.reset();
        tom707.reset();
        syn.reset();
        activeModel = Model::MClub;
        dc.reset();
        varState = baseSeed ^ 0x3c6ef372u;
    }

    void trigger (float velocity01, const VoiceControl& ctrl) noexcept
    {
        // The engine of the hit, not the live `model`, runs until the next hit.
        if (ctrl.model != activeModel)
        {
            tom909.reset();
            for (auto& c808 : tom808Banks)
                c808.reset();
            tom707.reset();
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
                tom909.trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                  clampf (ctrl.tone01,  0.0f, 1.0f),
                                  clampf (ctrl.punch01, 0.0f, 1.0f),
                                  ctrl.gearPitchTime,
                                  velGain, velBright, velDecScale,
                                  microVar.attackScale, microVar.decayScale,
                                  microVar.filterScale, microVar.pitchRatio });
                break;
            case Circuit::C808:
                tom808Banks[static_cast<std::size_t> (route.bank)].trigger ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                  clampf (ctrl.punch01, 0.0f, 1.0f),
                                  ctrl.gearPitchTime,
                                  velGain, velBright, velDecScale,
                                  velocityAttackMs (velBright, 0.25f, 1.55f) * microVar.attackScale,
                                  velocityAttackMs (velBright, 0.16f, 1.15f) * microVar.attackScale,
                                  0.30f + 0.70f * velBright,
                                  microVar.decayScale, microVar.filterScale, microVar.pitchRatio,
                                  tom808Banks[static_cast<std::size_t> (route.bank)].isRinging() });
                break;
            case Circuit::CSyn:
                syn.trigger (synTriggerInput (ctrl, velGain, velBright, microVar));
                break;
            case Circuit::C707:
                tom707.trigger (rom707Trigger (ctrl, velGain, velBright, microVar));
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
                sample = tom909.process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                           clampf (ctrl.tone01,  0.0f, 1.0f),
                                           clampf (ctrl.punch01, 0.0f, 1.0f),
                                           clampf (ctrl.drive01, 0.0f, 1.0f),
                                           ctrl.tuneSt - ctrl.chromaticSt, ctrl.chromaticSt,
                                           ctrl.gearPitchDepth }, noise);
                break;
            case Circuit::C808:
                sample = tom808Banks[static_cast<std::size_t> (route.bank)].process ({ clampf (ctrl.decay01, 0.0f, 1.0f),
                                           clampf (ctrl.tone01,  0.0f, 1.0f),
                                           clampf (ctrl.punch01, 0.0f, 1.0f),
                                           clampf (ctrl.drive01, 0.0f, 1.0f),
                                           ctrl.tuneSt, ctrl.gearPitchDepth }, noise);
                break;
            case Circuit::CSyn:
                sample = syn.process (synProcessInput (ctrl));
                break;
            case Circuit::C707:
                sample = tom707.process (rom707Process (ctrl));
                break;
        }
        return sanitize (dc.process (sample));
    }

    bool isActive() const noexcept
    {
        return tom909.isActive() || anyActive (tom808Banks) || tom707.isActive() || syn.isActive();
    }

private:
    void bindSyn() noexcept
    {
        syn.setProfile (synData != nullptr ? synData : &kDefaultSynTomData, static_cast<std::size_t> (reg));
    }

    std::uint32_t seedMask() const noexcept
    {
        return reg == TomRegister::Low ? 0x0u : (reg == TomRegister::Mid ? 0x3c6ef372u : 0xbb67ae85u);
    }

    TomRegister reg = TomRegister::Low;
    std::uint32_t baseSeed = 0x70a1c423u;
    std::uint32_t varState = 0x70a1c423u;
    NoiseGen noise;
    DcBlocker dc;
    Tom909 tom909;
    std::array<Tom808, kBanks808> tom808Banks; // one per engine on the 808 circuit (808, 606)
    Tom707 tom707;
    SynCircuit syn;
    const SynProfileData* synData = nullptr; // nullptr = the compiled profile of the slot
    Model activeModel = Model::MClub;
};

static_assert (VoiceContractCheck<TomVoice>::value);

} // namespace reza::dsp
