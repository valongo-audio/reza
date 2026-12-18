#pragma once

// Declarative 16-slot specification table and single-switch fixed-storage voice slot bank.
// Pure C++17 header-only: zero JUCE dependencies, zero virtuals, zero CRTP, zero std::variant, zero allocs.

#include "../RezaParams.h"
#include "VoiceBase.h"
#include "VoiceContract.h"
#include "VoicePool.h"
#include "KickVoice.h"
#include "SnareVoice.h"
#include "ClapVoice.h"
#include "HatVoice.h"
#include "TomVoice.h"
#include "PercVoice.h"
#include "CymbalVoice.h"
#include "CongaVoice.h"
#include "ShakerVoice.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace reza::dsp
{

/** Policy governing continuous in-place analog retriggering on a drum slot. */
enum class AnalogRetrigPolicy : std::uint8_t
{
    Never = 0,
    ModelControlled,
    Always
};

/** Declarative compile-time metadata for one of the 16 drum slots. */
struct SlotSpec
{
    std::uint32_t seedBase = 0u;
    float trim = 0.60f;
    bool mono = false;
    bool sampleMono = false;
    bool usesKickMonoFade = false;
    bool usesSnareStealFade = false;
    float rapidRollRingScale = 0.50f;
    AnalogRetrigPolicy analogRetrig = AnalogRetrigPolicy::Never;
    float snareBuzzCoupling = 0.0f;
    float (*baseFreqFn) (Model) noexcept = nullptr;
};

namespace detail
{

inline constexpr float kickPrimaryBaseFreq (Model m) noexcept    { return KickVoice::baseFreqHz (m, false); }
inline constexpr float kickSecondaryBaseFreq (Model m) noexcept  { return KickVoice::baseFreqHz (m, true); }
inline constexpr float snarePrimaryBaseFreq (Model m) noexcept   { return SnareVoice::baseFreqHz (m, false); }
inline constexpr float snareSecondaryBaseFreq (Model m) noexcept { return SnareVoice::baseFreqHz (m, true); }
inline constexpr float clapBaseFreq (Model m) noexcept           { return ClapVoice::baseFreqHz (m); }
inline constexpr float closedHatBaseFreq (Model m) noexcept      { return HatVoice::baseFreqHz (m, false); }
inline constexpr float openHatBaseFreq (Model m) noexcept        { return HatVoice::baseFreqHz (m, true); }
inline constexpr float lowTomBaseFreq (Model m) noexcept         { return TomVoice::baseFreqHz (m, TomRegister::Low); }
inline constexpr float midTomBaseFreq (Model m) noexcept         { return TomVoice::baseFreqHz (m, TomRegister::Mid); }
inline constexpr float highTomBaseFreq (Model m) noexcept        { return TomVoice::baseFreqHz (m, TomRegister::High); }
inline constexpr float rimshotBaseFreq (Model m) noexcept        { return PercVoice::baseFreqHz (m, false); }
inline constexpr float cowbellBaseFreq (Model m) noexcept        { return PercVoice::baseFreqHz (m, true); }
inline constexpr float crashBaseFreq (Model m) noexcept          { return CymbalVoice::baseFreqHz (m, false); }
inline constexpr float rideBaseFreq (Model m) noexcept           { return CymbalVoice::baseFreqHz (m, true); }
inline constexpr float congaBaseFreq (Model m) noexcept          { return CongaVoice::baseFreqHz (m); }
inline constexpr float shakerBaseFreq (Model m) noexcept         { return ShakerVoice::baseFreqHz (m); }

} // namespace detail

/**
 * Declarative specification for all 16 drum slots (Bank A 0..7 + Bank B 8..15).
 * Trim gains provide mix headroom so simultaneous hits across Bank A & B do not prematurely
 * crush Glue or SoftClip in MasterBus.
 */
inline constexpr std::array<SlotSpec, kNumVoices> kSlotTable {{
    // Bank A (0..7)
    // seed,  trim,  mono,  sMono, kFade, snSteal, roll,  retrig,                              buzz,  baseFreqFn
    {   0u, 0.78f, true,  true,  true,  false, 1.00f, AnalogRetrigPolicy::Always,          0.55f, &detail::kickPrimaryBaseFreq    }, // 0:  Kick A
    {  10u, 0.70f, false, false, false, true,  0.58f, AnalogRetrigPolicy::ModelControlled, 0.00f, &detail::snarePrimaryBaseFreq   }, // 1:  Snare A
    {  20u, 0.64f, false, false, false, false, 0.38f, AnalogRetrigPolicy::Never,           0.00f, &detail::clapBaseFreq           }, // 2:  Clap
    {  30u, 0.50f, true,  true,  true,  false, 1.00f, AnalogRetrigPolicy::Never,           0.00f, &detail::closedHatBaseFreq      }, // 3:  Closed Hat
    {  40u, 0.52f, false, false, false, false, 0.48f, AnalogRetrigPolicy::Never,           0.00f, &detail::openHatBaseFreq        }, // 4:  Open Hat
    {  50u, 0.68f, false, false, false, false, 0.45f, AnalogRetrigPolicy::ModelControlled, 0.85f, &detail::lowTomBaseFreq         }, // 5:  Low Tom
    {  60u, 0.62f, false, false, false, false, 0.50f, AnalogRetrigPolicy::Never,           0.00f, &detail::rimshotBaseFreq        }, // 6:  Rimshot
    {  70u, 0.50f, false, false, false, false, 0.72f, AnalogRetrigPolicy::Never,           0.00f, &detail::crashBaseFreq          }, // 7:  Crash
    // Bank B (8..15)
    {  80u, 0.76f, true,  true,  true,  false, 1.00f, AnalogRetrigPolicy::Always,          0.55f, &detail::kickSecondaryBaseFreq  }, // 8:  Kick B
    {  90u, 0.68f, false, false, false, true,  0.58f, AnalogRetrigPolicy::ModelControlled, 0.00f, &detail::snareSecondaryBaseFreq }, // 9:  Snare B
    { 100u, 0.66f, false, false, false, false, 0.45f, AnalogRetrigPolicy::ModelControlled, 0.65f, &detail::highTomBaseFreq        }, // 10: High Tom
    { 110u, 0.66f, false, false, false, false, 0.48f, AnalogRetrigPolicy::ModelControlled, 0.00f, &detail::congaBaseFreq          }, // 11: Conga
    { 120u, 0.60f, false, false, false, false, 0.50f, AnalogRetrigPolicy::Never,           0.00f, &detail::cowbellBaseFreq        }, // 12: Cowbell
    { 130u, 0.52f, false, false, false, false, 0.68f, AnalogRetrigPolicy::Never,           0.00f, &detail::rideBaseFreq           }, // 13: Ride
    { 140u, 0.52f, true,  true,  true,  false, 1.00f, AnalogRetrigPolicy::Never,           0.00f, &detail::shakerBaseFreq         }, // 14: Shaker
    { 150u, 0.67f, false, false, false, false, 0.45f, AnalogRetrigPolicy::ModelControlled, 0.75f, &detail::midTomBaseFreq         }, // 15: Mid Tom
}};

/** Resolves whether a slot performs continuous analog in-place retriggering for the active model. */
inline constexpr bool resolveAnalogRetrigger (AnalogRetrigPolicy policy, Model m) noexcept
{
    switch (policy)
    {
        case AnalogRetrigPolicy::Always:          return true;
        case AnalogRetrigPolicy::ModelControlled: return isAnalogRetriggerModel (m);
        case AnalogRetrigPolicy::Never:           return false;
    }
    return false;
}

/** Constexpr lookup of nominal base frequency for any slot and synthesis model via kSlotTable. */
inline constexpr float slotBaseFreqHz (int voiceIndex, Model m) noexcept
{
    if (voiceIndex < 0 || voiceIndex >= kNumVoices)
        return 100.0f;
    return kSlotTable[static_cast<std::size_t> (voiceIndex)].baseFreqFn (m);
}

static_assert (kSlotTable.size() == static_cast<std::size_t> (kNumVoices));
static_assert (slotBaseFreqHz (0, Model::MClub) > 0.0f);
static_assert (slotBaseFreqHz (15, Model::MClub) > 0.0f);

/**
 * Fixed-storage container for all 16 voice pools with a single compile-time-typed switch dispatcher.
 * Preserves the exact register -> prepare -> register ordering.
 */
struct VoiceSlotBank
{
    // Bank A slots (0..7)
    VoicePool<KickVoice>        kickSlot;
    VoicePool<SnareVoice, 4, 6> snareSlot; // 4-voice polyphony (+2 steal slots) for natural 1/32 snare rolls
    VoicePool<ClapVoice, 4, 6>  clapSlot;  // 4-voice polyphony (+2 steal slots) for layered clap rolls
    VoicePool<HatVoice>         closedHatSlot;
    VoicePool<HatVoice>         openHatSlot;
    VoicePool<TomVoice>         tomSlot;
    VoicePool<PercVoice>        percSlot;
    VoicePool<CymbalVoice>      cymbalSlot;

    // Bank B slots (8..15)
    VoicePool<KickVoice>        kickBSlot;
    VoicePool<SnareVoice, 4, 6> snareBSlot; // 4-voice polyphony (+2 steal slots) for natural 1/32 snare rolls
    VoicePool<TomVoice>         highTomSlot;
    VoicePool<CongaVoice>       congaSlot;
    VoicePool<PercVoice>        cowbellSlot;
    VoicePool<CymbalVoice>      rideSlot;
    VoicePool<ShakerVoice>      shakerSlot;
    VoicePool<TomVoice>         midTomSlot;

    /** Single switch dispatching a typed visitor lambda to one of the 16 voice pools. */
    template <typename Fn>
    inline auto withSlot (int voiceIndex, Fn&& fn) noexcept
        -> std::invoke_result_t<Fn&, decltype (kickSlot)&>
    {
        using Ret = std::invoke_result_t<Fn&, decltype (kickSlot)&>;
        switch (voiceIndex)
        {
            case 0:  return fn (kickSlot);
            case 1:  return fn (snareSlot);
            case 2:  return fn (clapSlot);
            case 3:  return fn (closedHatSlot);
            case 4:  return fn (openHatSlot);
            case 5:  return fn (tomSlot);
            case 6:  return fn (percSlot);
            case 7:  return fn (cymbalSlot);
            case 8:  return fn (kickBSlot);
            case 9:  return fn (snareBSlot);
            case 10: return fn (highTomSlot);
            case 11: return fn (congaSlot);
            case 12: return fn (cowbellSlot);
            case 13: return fn (rideSlot);
            case 14: return fn (shakerSlot);
            case 15: return fn (midTomSlot);
            default:
                if constexpr (! std::is_void_v<Ret>)
                    return Ret {};
                else
                    return;
        }
    }

    /** Visits all 16 slots in exact index order 0..15 with (int slotIndex, Pool& pool). */
    template <typename Fn>
    inline void forEachSlot (Fn&& fn) noexcept
    {
        for (int i = 0; i < kNumVoices; ++i)
            withSlot (i, [i, &fn] (auto& pool) noexcept { fn (i, pool); });
    }

    void configureVoiceModes() noexcept
    {
        for (auto& v : kickSlot.voices)      v.setSecondary (false);
        for (auto& v : kickBSlot.voices)     v.setSecondary (true);
        for (auto& v : snareSlot.voices)     v.setSecondary (false);
        for (auto& v : snareBSlot.voices)    v.setSecondary (true);
        for (auto& v : closedHatSlot.voices) v.setOpen (false);
        for (auto& v : openHatSlot.voices)   v.setOpen (true);
        for (auto& v : tomSlot.voices)       v.setRegister (TomRegister::Low);
        for (auto& v : highTomSlot.voices)   v.setRegister (TomRegister::High);
        for (auto& v : midTomSlot.voices)    v.setRegister (TomRegister::Mid);
        for (auto& v : percSlot.voices)      v.setCowbellMode (false);
        for (auto& v : cowbellSlot.voices)   v.setCowbellMode (true);
        for (auto& v : cymbalSlot.voices)    v.setRideMode (false);
        for (auto& v : rideSlot.voices)      v.setRideMode (true);
    }

    /** Prepares all 16 pools flanked by configureVoiceModes() to preserve exact register -> prepare -> register order. */
    void prepare (double sampleRate) noexcept
    {
        configureVoiceModes();

        forEachSlot ([sampleRate] (int idx, auto& pool) noexcept
        {
            pool.prepare (sampleRate, kSlotTable[static_cast<std::size_t> (idx)].seedBase);
        });

        configureVoiceModes();
    }

    void reset() noexcept
    {
        forEachSlot ([] (int, auto& pool) noexcept
        {
            pool.reset();
        });
    }

    /** Returns true when the buzz took a free sub-voice, which counts as a new hit for the wheel. */
    bool exciteSnareSympathetic (float strength01, const VoiceControl& snareCtrl, float bendTargetSt = 0.0f) noexcept
    {
        static_assert (HasExciteSympathetic<SnareVoice>::value,
                       "SnareVoice must provide exciteSympathetic(float, const VoiceControl&) noexcept");
        bool claimedFreeSlot = false;
        if (auto* voice = snareSlot.claimForExcite (snareCtrl.model, bendTargetSt, &claimedFreeSlot))
            voice->exciteSympathetic (strength01, snareCtrl);
        return claimedFreeSlot;
    }
};

} // namespace reza::dsp
