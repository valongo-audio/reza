#pragma once

// Stateless MIDI note-to-hit router, CC 120/123 panic filter and Pitch Bend rules for Reza.
// Pure C++17, zero JUCE dependency, zero audio synthesis dependency, zero heap allocations.

#include "../RezaParams.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace reza::dsp
{

/** Fixed wheel range in semitones each way: General MIDI's default and Casal's factory value. */
inline constexpr float kPitchBendRangeSt = 2.0f;

/** Single routed voice trigger emitted by MidiRouter. */
struct MidiHit
{
    int voiceIndex = -1;
    float velocity01 = 0.0f;
    float tuneOffsetSt = 0.0f;
};

/** Fixed-capacity hit list (at most one hit per slot) returned by MidiRouter::routeNoteOn. */
struct MidiHitList
{
    std::array<MidiHit, kNumVoices> hits {};
    int count = 0;

    void push (const MidiHit& hit) noexcept
    {
        if (count < kNumVoices)
            hits[static_cast<std::size_t> (count++)] = hit;
    }

    const MidiHit* begin() const noexcept { return hits.data(); }
    const MidiHit* end() const noexcept { return hits.data() + count; }
    bool empty() const noexcept { return count == 0; }
};

/**
 * Pure MIDI routing rules:
 *  - Channel filter (Omni = 0, or exact match 1..16).
 *  - Panic CCs: CC 120 (All Sound Off) and CC 123 (All Notes Off) on matching channel.
 *  - Pitch Bend and CC 121 (Reset All Controllers) on matching channel, dispatched before the rest of
 *    the messages sharing their sample position.
 *  - Note-On precedence (preserving slot order 0..15):
 *      1. Direct slot match across all 16 slots.
 *      2. Chromatic pitch-tracking fallback across all 16 slots (only if no direct match).
 */
struct MidiRouter
{
    static bool matchesChannel (int midiChannel1To16, const ParamBank& params) noexcept
    {
        const int targetChannel = params.getMidiChannel();
        return targetChannel == 0 || midiChannel1To16 == targetChannel;
    }

    static constexpr bool isPanicController (int ccNumber) noexcept
    {
        return ccNumber == 120 || ccNumber == 123;
    }

    static bool shouldTriggerPanic (int ccNumber, int midiChannel1To16, const ParamBank& params) noexcept
    {
        return isPanicController (ccNumber) && matchesChannel (midiChannel1To16, params);
    }

    /** 14-bit wheel value (0..16383, centre 8192) to semitones; the centre is exactly 0. */
    static constexpr float pitchBendSemitones (int wheelValue14) noexcept
    {
        return static_cast<float> (wheelValue14 - 8192) / 8192.0f * kPitchBendRangeSt;
    }

    static constexpr bool isResetAllControllers (int ccNumber) noexcept
    {
        return ccNumber == 121;
    }

    /**
     * Raw-byte test for the messages processBlock handles first at each sample position: Pitch Bend
     * and CC 121, so that a wheel recentred on the same sample as a NoteOn never depends on host ordering.
     */
    static constexpr bool isBendPassMessage (const std::uint8_t* data, int numBytes) noexcept
    {
        return numBytes >= 2
            && ((data[0] & 0xF0) == 0xE0
                || ((data[0] & 0xF0) == 0xB0 && isResetAllControllers (data[1])));
    }

    static MidiHitList routeNoteOn (int midiNote, float velocity01, int midiChannel1To16, const ParamBank& params) noexcept
    {
        MidiHitList out;

        if (velocity01 <= 0.0f)
            return out;

        if (! matchesChannel (midiChannel1To16, params))
            return out;

        for (int v = 0; v < kNumVoices; ++v)
        {
            if (params.getMidiNote (v) == midiNote)
                out.push ({ v, velocity01, 0.0f });
        }
        if (! out.empty())
            return out;

        // Optional Chromatic Mode MIDI pitch-tracking when no slot owns the exact note directly:
        // Tracks incoming MIDI notes within +/-SampleChromaticRange semitones around the voice's root midiNote.
        for (int v = 0; v < kNumVoices; ++v)
        {
            if (params.getVoice (v, VoiceParam::SampleChromatic) > 0.5f)
            {
                const int rootNote = params.getMidiNote (v);
                const int deltaSt  = midiNote - rootNote;
                const int maxRange = std::clamp (
                    static_cast<int> (std::lround (params.getVoice (v, VoiceParam::SampleChromaticRange))), 1, 24);
                if (std::abs (deltaSt) <= maxRange)
                    out.push ({ v, velocity01, static_cast<float> (deltaSt) });
            }
        }

        return out;
    }
};

} // namespace reza::dsp
