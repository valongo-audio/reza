#pragma once

// CC override layer: a CC does not write to the host parameter, it overrides the ParamBank value
// that syncHostParamsToBank() copies from the host every block. The override holds until the knob (UI or host
// automation) moves, the selected voice changes, a kit or state loads, or the map changes.
// Pure C++17, zero JUCE dependency. Fixed arrays and atomics only: no allocation, no locks.
//
// Threads: handleController()/filterHost()/beginBlock() belong to the audio thread. requestRelease() and
// isActive() are for the message thread (isActive lets its own host-to-bank copy leave overridden values alone).

#include "../RezaParams.h"
#include "CcMap.h"
#include "MidiRouter.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace reza::dsp
{

class CcOverride
{
public:
    /** Message thread. Drops every override at the start of the next audio block. */
    void requestRelease() noexcept { releaseGeneration.fetch_add (1u, std::memory_order_release); }

    /** Any thread. True while a CC holds the bank value of this parameter. */
    bool isActive (int index) const noexcept
    {
        return index >= 0 && index < kTotalParams
            && active[static_cast<std::size_t> (index)].load (std::memory_order_relaxed);
    }

    /** Audio thread, once per block before the host-to-bank copy: applies pending release requests. */
    void beginBlock() noexcept
    {
        const std::uint32_t gen = releaseGeneration.load (std::memory_order_acquire);
        if (gen == seenGeneration)
            return;
        seenGeneration = gen;
        for (auto& a : active)
            a.store (false, std::memory_order_relaxed);
    }

    /**
     * Audio thread, once per block and parameter: given the value the host holds now, returns the value the bank
     * must get. A host value that differs from the one read in the previous block (knob or automation) releases
     * the override; otherwise an active override keeps its CC value.
     */
    float filterHost (int index, float host) noexcept
    {
        const auto i = static_cast<std::size_t> (index);
        const float previous = lastHost[i];
        lastHost[i] = host;

        if (! active[i].load (std::memory_order_relaxed))
            return host;

        if (! std::isnan (previous) && host != previous)
        {
            active[i].store (false, std::memory_order_relaxed);
            return host;
        }
        return values[i].load (std::memory_order_relaxed);
    }

    /**
     * Audio thread, at the sample position of the message. CC -> bank index and real value (the knob's own curve),
     * stored in the override and written to the bank so the next chunk of this block already hears it. Messages on
     * other channels, CC 120/121/123 and unmapped CCs are ignored. Returns true when an entry took the value.
     */
    bool handleController (const CcMap& map, int cc, int value7, int midiChannel1To16, int selectedVoice,
                           ParamBank& bank) noexcept
    {
        if (! CcMap::isAssignableCc (cc) || ! MidiRouter::matchesChannel (midiChannel1To16, bank))
            return false;

        const CcResolved r = map.resolve (cc, value7, selectedVoice);
        if (! r.valid)
            return false;

        const auto i = static_cast<std::size_t> (r.bankIndex);
        values[i].store (r.value, std::memory_order_relaxed);
        active[i].store (true, std::memory_order_relaxed);
        hits[i].fetch_add (1u, std::memory_order_relaxed);
        bank.set (r.bankIndex, r.value);
        return true;
    }

    /** Any thread. The value an active override holds (0 when none); for tests and the live arc of the UI. */
    float valueOf (int index) const noexcept
    {
        return isActive (index) ? values[static_cast<std::size_t> (index)].load (std::memory_order_relaxed) : 0.0f;
    }

    /** Any thread. How many CCs this parameter has taken since start; the editor flashes the badge on a change. */
    std::uint32_t hitCount (int index) const noexcept
    {
        return index >= 0 && index < kTotalParams ? hits[static_cast<std::size_t> (index)].load (std::memory_order_relaxed) : 0u;
    }

    CcOverride() noexcept
    {
        for (auto& h : hits)
            h.store (0u, std::memory_order_relaxed);
        lastHost.fill (std::nanf (""));
        for (auto& a : active)
            a.store (false, std::memory_order_relaxed);
        for (auto& v : values)
            v.store (0.0f, std::memory_order_relaxed);
    }

    CcOverride (const CcOverride&) = delete;
    CcOverride& operator= (const CcOverride&) = delete;

private:
    std::array<std::atomic<bool>, kTotalParams> active {};
    std::array<std::atomic<float>, kTotalParams> values {};
    std::array<std::atomic<std::uint32_t>, kTotalParams> hits {};
    std::array<float, kTotalParams> lastHost {}; // audio thread only
    std::atomic<std::uint32_t> releaseGeneration { 0u };
    std::uint32_t seenGeneration = 0u;           // audio thread only
};

static_assert (std::atomic<bool>::is_always_lock_free && std::atomic<float>::is_always_lock_free,
               "override flags and values must be lock-free (audio thread)");

} // namespace reza::dsp
