#include "check.h"
#include "RezaParams.h"
#include "dsp/MidiRouter.h"

#include <array>
#include <cmath>

using namespace reza;
using namespace reza::dsp;

namespace
{

struct ExpectedHit
{
    bool mapped = false;
    int voiceIndex = -1;
    float tuneOffsetSt = 0.0f;
};

} // namespace

TEST (midi_router_all_128_notes_default_kit)
{
    ParamBank params;

    std::array<ExpectedHit, 128> expected {};
    // 16 direct default slot notes (Bank A: 0..7, Bank B: 8..15); no legacy detours
    expected[36] = { true,  0,  0.0f }; // Kick A
    expected[38] = { true,  1,  0.0f }; // Snare A
    expected[39] = { true,  2,  0.0f }; // Clap
    expected[42] = { true,  3,  0.0f }; // Closed Hat
    expected[46] = { true,  4,  0.0f }; // Open Hat
    expected[45] = { true,  5,  0.0f }; // Low Tom
    expected[37] = { true,  6,  0.0f }; // Rimshot
    expected[49] = { true,  7,  0.0f }; // Crash
    expected[35] = { true,  8,  0.0f }; // Kick B
    expected[40] = { true,  9,  0.0f }; // Snare B
    expected[48] = { true, 10,  0.0f }; // High Tom
    expected[63] = { true, 11,  0.0f }; // Conga
    expected[56] = { true, 12,  0.0f }; // Cowbell
    expected[51] = { true, 13,  0.0f }; // Ride
    expected[70] = { true, 14,  0.0f }; // Shaker
    expected[47] = { true, 15,  0.0f }; // Mid Tom

    int mappedCount = 0;
    int unmappedCount = 0;

    for (int note = 0; note < 128; ++note)
    {
        const float vel = static_cast<float> (note + 1) / 128.0f;
        const MidiHitList list = MidiRouter::routeNoteOn (note, vel, 1, params);
        const ExpectedHit& exp = expected[static_cast<std::size_t> (note)];

        CHECK (list.end() - list.begin() == list.count);
        if (exp.mapped)
        {
            ++mappedCount;
            CHECK (! list.empty());
            CHECK (list.count == 1);
            CHECK (list.hits[0].voiceIndex == exp.voiceIndex);
            CHECK (std::fabs (list.hits[0].velocity01 - vel) < 1e-6f);
            CHECK (std::fabs (list.hits[0].tuneOffsetSt - exp.tuneOffsetSt) < 1e-6f);
        }
        else
        {
            ++unmappedCount;
            CHECK (list.empty());
            CHECK (list.count == 0);
        }
    }

    CHECK (mappedCount == 16);
    CHECK (unmappedCount == 112);

    // Retired multi-tom (41, 43, 50) and clap-layer (58, 59) detour notes must produce zero hits
    for (const int retiredNote : { 41, 43, 50, 58, 59 })
        CHECK (MidiRouter::routeNoteOn (retiredNote, 0.9f, 1, params).empty());

    // Reassigning Mid Tom away from note 47 must NOT fall back to High Tom
    params.setMidiNote (15, 54);
    CHECK (MidiRouter::routeNoteOn (47, 0.8f, 1, params).empty());
    const MidiHitList hits54 = MidiRouter::routeNoteOn (54, 0.8f, 1, params);
    CHECK (hits54.count == 1 && hits54.hits[0].voiceIndex == 15);
}

TEST (midi_router_repeated_and_shared_notes)
{
    ParamBank params;

    // Assign multiple slots to note 50, while also enabling chromatic on slot 10 (root 48).
    // Direct matches take precedence over chromatic pitch-tracking.
    params.setMidiNote (0, 50);
    params.setMidiNote (5, 50);
    params.setMidiNote (12, 50);
    params.setVoice (10, VoiceParam::SampleChromatic, 1.0f);
    params.setVoice (10, VoiceParam::SampleChromaticRange, 12.0f);

    const MidiHitList hits50 = MidiRouter::routeNoteOn (50, 0.85f, 1, params);
    CHECK (hits50.count == 3);
    CHECK (hits50.hits[0].voiceIndex == 0);
    CHECK (hits50.hits[1].voiceIndex == 5);
    CHECK (hits50.hits[2].voiceIndex == 12);
    for (const auto& h : hits50)
    {
        CHECK (std::fabs (h.velocity01 - 0.85f) < 1e-6f);
        CHECK (std::fabs (h.tuneOffsetSt) < 1e-6f);
    }

    // Assign multiple slots to note 58 -> fires only the directly assigned slots in order.
    params.setMidiNote (1, 58);
    params.setMidiNote (15, 58);
    const MidiHitList hits58 = MidiRouter::routeNoteOn (58, 0.6f, 1, params);
    CHECK (hits58.count == 2);
    CHECK (hits58.hits[0].voiceIndex == 1);
    CHECK (hits58.hits[1].voiceIndex == 15);

    // All 16 slots mapped to the same note must emit all 16 hits in exact slot order 0..15.
    for (int v = 0; v < kNumVoices; ++v)
        params.setMidiNote (v, 60);

    const MidiHitList hitsAll = MidiRouter::routeNoteOn (60, 0.9f, 1, params);
    CHECK (hitsAll.count == kNumVoices);
    for (int v = 0; v < kNumVoices; ++v)
    {
        CHECK (hitsAll.hits[static_cast<std::size_t> (v)].voiceIndex == v);
        CHECK (std::fabs (hitsAll.hits[static_cast<std::size_t> (v)].velocity01 - 0.9f) < 1e-6f);
        CHECK (std::fabs (hitsAll.hits[static_cast<std::size_t> (v)].tuneOffsetSt) < 1e-6f);
    }
}

TEST (midi_router_chromatic_mode)
{
    ParamBank params;

    // Enable chromatic tracking on slot 11 (Conga, default root 63) with range +/-5 semitones.
    params.setVoice (11, VoiceParam::SampleChromatic, 1.0f);
    params.setVoice (11, VoiceParam::SampleChromaticRange, 5.0f);

    // Exact negative boundary: note 58 (-5 st).
    const MidiHitList hitLowEdge = MidiRouter::routeNoteOn (58, 0.7f, 1, params);
    CHECK (hitLowEdge.count == 1);
    CHECK (hitLowEdge.hits[0].voiceIndex == 11);
    CHECK (std::fabs (hitLowEdge.hits[0].tuneOffsetSt - (-5.0f)) < 1e-6f);

    // Mid negative offset: note 60 (-3 st)
    const MidiHitList hitNeg = MidiRouter::routeNoteOn (60, 0.75f, 1, params);
    CHECK (hitNeg.count == 1);
    CHECK (hitNeg.hits[0].voiceIndex == 11);
    CHECK (std::fabs (hitNeg.hits[0].tuneOffsetSt - (-3.0f)) < 1e-6f);

    // Exact positive boundary: note 68 (+5 st)
    const MidiHitList hitHighEdge = MidiRouter::routeNoteOn (68, 0.8f, 1, params);
    CHECK (hitHighEdge.count == 1);
    CHECK (hitHighEdge.hits[0].voiceIndex == 11);
    CHECK (std::fabs (hitHighEdge.hits[0].tuneOffsetSt - 5.0f) < 1e-6f);

    // Just outside +/-5 range: notes 57 (-6) and 69 (+6) produce 0 hits.
    CHECK (MidiRouter::routeNoteOn (57, 0.8f, 1, params).empty());
    CHECK (MidiRouter::routeNoteOn (69, 0.8f, 1, params).empty());

    // Direct match at root note 63 hits slot 11 with 0 st offset.
    const MidiHitList hitRoot = MidiRouter::routeNoteOn (63, 0.9f, 1, params);
    CHECK (hitRoot.count == 1);
    CHECK (hitRoot.hits[0].voiceIndex == 11);
    CHECK (std::fabs (hitRoot.hits[0].tuneOffsetSt) < 1e-6f);

    // Direct match on another slot inside chromatic range suppresses chromatic tracking.
    params.setMidiNote (14, 65);
    const MidiHitList hitDirectWins = MidiRouter::routeNoteOn (65, 0.65f, 1, params);
    CHECK (hitDirectWins.count == 1);
    CHECK (hitDirectWins.hits[0].voiceIndex == 14);
    CHECK (std::fabs (hitDirectWins.hits[0].tuneOffsetSt) < 1e-6f);

    // Multiple overlapping chromatic slots fire in slot order with their respective semitone offsets.
    params.setMidiNote (14, 70);
    params.setVoice (11, VoiceParam::SampleChromaticRange, 6.0f);
    params.setVoice (14, VoiceParam::SampleChromatic, 1.0f);
    params.setVoice (14, VoiceParam::SampleChromaticRange, 6.0f);

    const MidiHitList hitMultiChrom = MidiRouter::routeNoteOn (66, 0.5f, 1, params);
    CHECK (hitMultiChrom.count == 2);
    CHECK (hitMultiChrom.hits[0].voiceIndex == 11);
    CHECK (std::fabs (hitMultiChrom.hits[0].tuneOffsetSt - 3.0f) < 1e-6f);
    CHECK (hitMultiChrom.hits[1].voiceIndex == 14);
    CHECK (std::fabs (hitMultiChrom.hits[1].tuneOffsetSt - (-4.0f)) < 1e-6f);

    // Minimum (1) and maximum (24) chromatic range boundaries.
    params.setVoice (14, VoiceParam::SampleChromatic, 0.0f);
    params.setVoice (11, VoiceParam::SampleChromaticRange, 1.0f);
    CHECK (MidiRouter::routeNoteOn (62, 0.5f, 1, params).count == 1);
    CHECK (MidiRouter::routeNoteOn (64, 0.5f, 1, params).count == 1);
    CHECK (MidiRouter::routeNoteOn (61, 0.5f, 1, params).empty());
    CHECK (MidiRouter::routeNoteOn (65, 0.5f, 1, params).empty());

    params.setVoice (11, VoiceParam::SampleChromaticRange, 24.0f);
    const MidiHitList hitMax24 = MidiRouter::routeNoteOn (87, 0.5f, 1, params);
    CHECK (hitMax24.count == 1);
    CHECK (std::fabs (hitMax24.hits[0].tuneOffsetSt - 24.0f) < 1e-6f);
    CHECK (MidiRouter::routeNoteOn (88, 0.5f, 1, params).empty());
}

TEST (midi_router_channel_filter_velocity_and_panic_cc)
{
    ParamBank params;

    // Omni (channel 0) accepts all MIDI channels 1..16.
    params.setMidiChannel (0);
    for (int ch = 1; ch <= 16; ++ch)
    {
        CHECK (MidiRouter::matchesChannel (ch, params));
        const MidiHitList hits = MidiRouter::routeNoteOn (36, 0.8f, ch, params);
        CHECK (hits.count == 1);
        CHECK (hits.hits[0].voiceIndex == 0);
        CHECK (MidiRouter::shouldTriggerPanic (120, ch, params));
        CHECK (MidiRouter::shouldTriggerPanic (123, ch, params));
    }

    // Only CC 120 and CC 123 are panic controllers.
    for (int cc = 0; cc < 128; ++cc)
    {
        const bool expectedPanic = (cc == 120 || cc == 123);
        CHECK (MidiRouter::isPanicController (cc) == expectedPanic);
        CHECK (MidiRouter::shouldTriggerPanic (cc, 1, params) == expectedPanic);
    }

    // Specific channel (channel 10) accepts only channel 10 and rejects all others.
    params.setMidiChannel (10);
    params.setVoice (11, VoiceParam::SampleChromatic, 1.0f);
    params.setVoice (11, VoiceParam::SampleChromaticRange, 4.0f);

    for (int ch = 1; ch <= 16; ++ch)
    {
        const bool match = (ch == 10);
        CHECK (MidiRouter::matchesChannel (ch, params) == match);
        CHECK (MidiRouter::routeNoteOn (36, 0.8f, ch, params).count == (match ? 1 : 0)); // direct
        CHECK (MidiRouter::routeNoteOn (65, 0.8f, ch, params).count == (match ? 1 : 0)); // chromatic
        CHECK (MidiRouter::routeNoteOn (41, 0.8f, ch, params).empty());                  // retired detour
        CHECK (MidiRouter::routeNoteOn (58, 0.8f, ch, params).empty());                  // retired detour
        CHECK (MidiRouter::shouldTriggerPanic (120, ch, params) == match);
        CHECK (MidiRouter::shouldTriggerPanic (123, ch, params) == match);
        CHECK (! MidiRouter::shouldTriggerPanic (64, ch, params));
        CHECK (! MidiRouter::shouldTriggerPanic (121, ch, params));
    }

    // Non-positive velocity is always ignored even on matching channel.
    CHECK (MidiRouter::routeNoteOn (36, 0.0f, 10, params).empty());
    CHECK (MidiRouter::routeNoteOn (36, -0.25f, 10, params).empty());
    CHECK (MidiRouter::routeNoteOn (65, 0.0f, 10, params).empty());
}
