#pragma once

// Model -> (circuit, data) table. The one place that says which circuit plays each engine and with
// which data set: a voice dispatches on the circuit and keeps one instance of it per engine that plays it (a
// "bank"), prepared with that engine's data. An engine that reuses a circuit only adds a row here and its data file.
// Pure C++17, zero JUCE.

#include "../RezaParams.h"
#include "RezaEngine808Data.h"
#include "RezaEngine606Data.h"
#include "RezaEngine707Data.h"

#include <array>
#include <cstddef>

namespace reza::dsp
{

/** The circuits: one class per family in Source/engines/<circuit>/. */
enum class Circuit
{
    C909,
    C808,
    C707, // PCM: one RomPlayer per hit
    CSyn  // SYN: one SynCircuit per voice, voiced by the profile of the slot's family (engines/syn/)
};

struct ModelRoute
{
    Circuit circuit;
    int bank; // instance of the circuit inside the voice, one per engine that plays it
};

/** Engines that play the 808 circuits: 808 (bank 0) and 606 (bank 1). */
inline constexpr int kBanks808 = 2;

inline constexpr ModelRoute routeOf (Model m) noexcept
{
    // No `default`: -Wswitch flags a new engine that lacks its row.
    switch (m)
    {
        case Model::MClub:  return { Circuit::C909, 0 };
        case Model::MWarm:  return { Circuit::C808, 0 };
        case Model::MSnap:  return { Circuit::C808, 1 };
        case Model::MPcm:  return { Circuit::C707, 0 };
        case Model::MReza:  return { Circuit::CSyn, 0 };
        case Model::Count: break;
    }
    return { Circuit::C909, 0 };
}

/** Compiled data of each 808-circuit bank, by family (index = ModelRoute::bank). */
inline constexpr std::array<const Kick808Data*, kBanks808>    kKick808Banks    {{ &kDefaultKick808Data,    &kDefaultKick606Data }};
inline constexpr std::array<const Snare808Data*, kBanks808>   kSnare808Banks   {{ &kDefaultSnare808Data,   &kDefaultSnare606Data }};
inline constexpr std::array<const Clap808Data*, kBanks808>    kClap808Banks    {{ &kDefaultClap808Data,    &kDefaultClap606Data }};
inline constexpr std::array<const Hat808Data*, kBanks808>     kHat808Banks     {{ &kDefaultHat808Data,     &kDefaultHat606Data }};
inline constexpr std::array<const Tom808Data*, kBanks808>     kTom808Banks     {{ &kDefaultTom808Data,     &kDefaultTom606Data }};
inline constexpr std::array<const Rim808Data*, kBanks808>     kRim808Banks     {{ &kDefaultRim808Data,     &kDefaultRim606Data }};
inline constexpr std::array<const Cowbell808Data*, kBanks808> kCowbell808Banks {{ &kDefaultCowbell808Data, &kDefaultCowbell606Data }};
inline constexpr std::array<const Cymbal808Data*, kBanks808>  kCrash808Banks   {{ &kDefaultCrash808Data,   &kDefaultCrash606Data }};
inline constexpr std::array<const Cymbal808Data*, kBanks808>  kRide808Banks    {{ &kDefaultRide808Data,    &kDefaultRide606Data }};
inline constexpr std::array<const Conga808Data*, kBanks808>   kConga808Banks   {{ &kDefaultConga808Data,   &kDefaultConga606Data }};
inline constexpr std::array<const Shaker808Data*, kBanks808>  kShaker808Banks  {{ &kDefaultShaker808Data,  &kDefaultShaker606Data }};

/** Bank of `m` on the 808 circuits, or -1 when another circuit plays it. */
inline constexpr int bank808 (Model m) noexcept
{
    const auto r = routeOf (m);
    return r.circuit == Circuit::C808 ? r.bank : -1;
}

/** Points bank `bank` of `circuits` at `data`, or at that bank's compiled data when null. */
template <typename Circ, typename Data>
inline void setBankData (std::array<Circ, kBanks808>& circuits, const std::array<const Data*, kBanks808>& compiled,
                         int bank, const Data* data) noexcept
{
    if (bank < 0 || bank >= kBanks808)
        return;
    const auto b = static_cast<std::size_t> (bank);
    circuits[b].setData (data != nullptr ? data : compiled[b]);
}

template <typename Circ, typename Data>
inline void initBanks (std::array<Circ, kBanks808>& circuits, const std::array<const Data*, kBanks808>& compiled) noexcept
{
    for (int b = 0; b < kBanks808; ++b)
        setBankData (circuits, compiled, b, static_cast<const Data*> (nullptr));
}

template <typename Circ, std::size_t N>
inline bool anyActive (const std::array<Circ, N>& circuits) noexcept
{
    for (const auto& c : circuits)
        if (c.isActive())
            return true;
    return false;
}

} // namespace reza::dsp
