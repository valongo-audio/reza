#pragma once

// Compile-time voice contract traits and optional capability checks.
// Pure C++17 header-only: zero JUCE dependencies, zero virtuals, zero CRTP, zero std::variant.

#include "VoiceBase.h"

#include <cstdint>
#include <type_traits>
#include <utility>

namespace reza::dsp
{

// --- Mandatory voice contract traits ---
// noexcept stays out of the template arguments: MSVC rejects it inside std::enable_if_t (C2056).

template <typename VoiceT, typename = void>
struct HasVoicePrepare : std::false_type {};

template <typename VoiceT>
struct HasVoicePrepare<VoiceT, std::void_t<decltype (std::declval<VoiceT&>().prepare (44100.0, static_cast<std::uint32_t> (0u)))>>
{
    static constexpr bool value = std::is_void_v<decltype (std::declval<VoiceT&>().prepare (44100.0, static_cast<std::uint32_t> (0u)))>
                                  && noexcept (std::declval<VoiceT&>().prepare (44100.0, static_cast<std::uint32_t> (0u)));
};

template <typename VoiceT, typename = void>
struct HasVoiceReset : std::false_type {};

template <typename VoiceT>
struct HasVoiceReset<VoiceT, std::void_t<decltype (std::declval<VoiceT&>().reset())>>
{
    static constexpr bool value = std::is_void_v<decltype (std::declval<VoiceT&>().reset())>
                                  && noexcept (std::declval<VoiceT&>().reset());
};

template <typename VoiceT, typename = void>
struct HasVoiceTrigger : std::false_type {};

template <typename VoiceT>
struct HasVoiceTrigger<VoiceT, std::void_t<decltype (std::declval<VoiceT&>().trigger (1.0f, std::declval<const VoiceControl&>()))>>
{
    static constexpr bool value = std::is_void_v<decltype (std::declval<VoiceT&>().trigger (1.0f, std::declval<const VoiceControl&>()))>
                                  && noexcept (std::declval<VoiceT&>().trigger (1.0f, std::declval<const VoiceControl&>()));
};

template <typename VoiceT, typename = void>
struct HasVoiceProcess : std::false_type {};

template <typename VoiceT>
struct HasVoiceProcess<VoiceT, std::void_t<decltype (std::declval<VoiceT&>().process (std::declval<const VoiceControl&>()))>>
{
    static constexpr bool value = std::is_same_v<decltype (std::declval<VoiceT&>().process (std::declval<const VoiceControl&>())), float>
                                  && noexcept (std::declval<VoiceT&>().process (std::declval<const VoiceControl&>()));
};

template <typename VoiceT, typename = void>
struct HasVoiceIsActive : std::false_type {};

template <typename VoiceT>
struct HasVoiceIsActive<VoiceT, std::void_t<decltype (std::declval<const VoiceT&>().isActive())>>
{
    static constexpr bool value = std::is_same_v<decltype (std::declval<const VoiceT&>().isActive()), bool>
                                  && noexcept (std::declval<const VoiceT&>().isActive());
};

/** Combined compile-time check for the mandatory Reza voice contract. */
template <typename VoiceT>
inline constexpr bool kSatisfiesVoiceContract =
    std::is_default_constructible_v<VoiceT>
    && ! std::is_polymorphic_v<VoiceT>
    && HasVoicePrepare<VoiceT>::value
    && HasVoiceReset<VoiceT>::value
    && HasVoiceTrigger<VoiceT>::value
    && HasVoiceProcess<VoiceT>::value
    && HasVoiceIsActive<VoiceT>::value;

/** Instantiates granular static_assert diagnostics for every mandatory voice requirement. */
template <typename VoiceT>
struct VoiceContractCheck
{
    static_assert (std::is_default_constructible_v<VoiceT>,
                   "VoiceT must be default-constructible for fixed-size VoicePool storage");
    static_assert (! std::is_polymorphic_v<VoiceT>,
                   "VoiceT must not declare virtual functions");
    static_assert (HasVoicePrepare<VoiceT>::value,
                   "VoiceT must provide void prepare(double, std::uint32_t) noexcept");
    static_assert (HasVoiceReset<VoiceT>::value,
                   "VoiceT must provide void reset() noexcept");
    static_assert (HasVoiceTrigger<VoiceT>::value,
                   "VoiceT must provide void trigger(float, const VoiceControl&) noexcept");
    static_assert (HasVoiceProcess<VoiceT>::value,
                   "VoiceT must provide float process(const VoiceControl&) noexcept");
    static_assert (HasVoiceIsActive<VoiceT>::value,
                   "VoiceT must provide bool isActive() const noexcept");

    static constexpr bool value = kSatisfiesVoiceContract<VoiceT>;
};

// --- Optional voice capability traits ---

/** Detects voices that support sympathetic excitation from other slots (Snare Buzz). */
template <typename VoiceT, typename = void>
struct HasExciteSympathetic : std::false_type {};

template <typename VoiceT>
struct HasExciteSympathetic<VoiceT, std::void_t<decltype (std::declval<VoiceT&>().exciteSympathetic (0.5f, std::declval<const VoiceControl&>()))>>
{
    static constexpr bool value = std::is_void_v<decltype (std::declval<VoiceT&>().exciteSympathetic (0.5f, std::declval<const VoiceControl&>()))>
                                  && noexcept (std::declval<VoiceT&>().exciteSympathetic (0.5f, std::declval<const VoiceControl&>()));
};

} // namespace reza::dsp
