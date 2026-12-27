// Pitch Bend on Chromatic slots.

#include "check.h"
#include "dsp/DrumEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

using namespace reza;
using namespace reza::dsp;

namespace
{

constexpr double kSr = 48000.0;
constexpr int kWheelMin = 0;     // exactly -2 st
constexpr int kWheelCentre = 8192;
constexpr int kWheelMax = 16383;

std::shared_ptr<const SampleBuffer> makeBendSample()
{
    auto buf = std::make_shared<SampleBuffer>();
    buf->sampleRate = kSr;
    buf->filePath = "pitch_bend_test.wav";
    buf->samples.resize (24000);
    for (std::size_t i = 0; i < buf->samples.size(); ++i)
    {
        const double t = static_cast<double> (i) / kSr;
        buf->samples[i] = static_cast<float> (0.7 * std::exp (-t * 6.0) * std::sin (6.283185307179586 * 330.0 * t));
    }
    return buf;
}

/** Engine plus its parameters, rendering the Main bus into one growing mono-pair vector. */
struct Rig
{
    const std::unique_ptr<DrumEngine> engineOwner = std::make_unique<DrumEngine>();
    DrumEngine& engine = *engineOwner;
    ParamBank params;
    std::vector<float> out;

    Rig()
    {
        engine.prepare (kSr);
        params.applySnapshot (KitSnapshot::makeDefault());
    }

    void render (int frames)
    {
        for (int i = 0; i < frames; ++i)
        {
            float l = 0.0f, r = 0.0f;
            engine.processSample (l, r, params);
            out.push_back (l);
            out.push_back (r);
        }
    }

    void wheel (int value, int channel = 1) { engine.handlePitchWheel (value, channel, params); }
    void cc (int number, int channel = 1)   { engine.handleMidiController (number, 0, channel, params); }
    void note (int midiNote)                { engine.noteOn (midiNote, 0.9f, 1, params); }

    /** Layers the test sample on one slot at 50 % mix. */
    void addSample (int slot)
    {
        engine.publishVoiceSample (slot, makeBendSample());
        params.setVoice (slot, VoiceParam::SampleMix, 50.0f);
    }

    /** Leaves `slot` as the only Chromatic one, rooted at note 60, with every other slot far from that range. */
    void isolateChromatic (int slot)
    {
        for (int v = 0; v < kNumVoices; ++v)
        {
            params.setMidiNote (v, 90 + v);
            params.setVoice (v, VoiceParam::SampleChromatic, 0.0f);
        }
        params.setMidiNote (slot, 60);
        params.setVoice (slot, VoiceParam::SampleChromatic, 1.0f);
        params.setVoice (slot, VoiceParam::SampleChromaticRange, 12.0f);
    }
};

bool bitIdentical (const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::memcmp (a.data(), b.data(), a.size() * sizeof (float)) == 0;
}

bool allFinite (const std::vector<float>& v)
{
    return std::all_of (v.begin(), v.end(), [] (float x) { return std::isfinite (x); });
}

/** Plays every default note twice, calling `between` before each hit and halfway through its tail. */
template <typename Fn>
std::vector<float> renderPattern (Rig& rig, Fn&& between)
{
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int v = 0; v < kNumVoices; ++v)
        {
            between (rig);
            rig.note (rig.params.getMidiNote (v));
            rig.render (300);
            between (rig);
            rig.render (300);
        }
    }
    return rig.out;
}

constexpr int kRimshotSlot = 6; // polyphonic and never retriggered in place

} // namespace

TEST (pitch_bend_router_rules)
{
    CHECK (MidiRouter::pitchBendSemitones (kWheelCentre) == 0.0f);
    CHECK (MidiRouter::pitchBendSemitones (kWheelMin) == -2.0f);
    CHECK (std::fabs (MidiRouter::pitchBendSemitones (kWheelMax) - 2.0f) < 3.0e-4f);
    CHECK (MidiRouter::pitchBendSemitones (12288) == 1.0f);

    const auto firstPass = [] (std::uint8_t status, std::uint8_t data1, int numBytes)
    {
        const std::uint8_t bytes[3] { status, data1, 0 };
        return MidiRouter::isBendPassMessage (bytes, numBytes);
    };

    for (int ch = 0; ch < 16; ++ch)
    {
        CHECK (firstPass (static_cast<std::uint8_t> (0xE0 + ch), 0, 3));   // Pitch Bend
        CHECK (firstPass (static_cast<std::uint8_t> (0xB0 + ch), 121, 3)); // Reset All Controllers
        CHECK (! firstPass (static_cast<std::uint8_t> (0xB0 + ch), 120, 3));
        CHECK (! firstPass (static_cast<std::uint8_t> (0xB0 + ch), 123, 3));
        CHECK (! firstPass (static_cast<std::uint8_t> (0x90 + ch), 121, 3));
        CHECK (! firstPass (static_cast<std::uint8_t> (0x80 + ch), 60, 3));
    }
    CHECK (! firstPass (0xF8, 0, 1)); // single-byte messages never read past their end
    CHECK (! firstPass (0xD0, 121, 2));
}

TEST (pitch_bend_centre_is_bit_identical)
{
    const auto run = [] (bool sendCentre)
    {
        Rig rig;
        for (int v = 0; v < kNumVoices; ++v)
            rig.params.setVoice (v, VoiceParam::SampleChromatic, 1.0f);
        rig.params.setMaster (MasterParam::SnareBuzz, 55.0f);
        rig.addSample (0);
        rig.addSample (kRimshotSlot);
        return renderPattern (rig, [sendCentre] (Rig& r)
        {
            if (sendCentre)
                r.wheel (kWheelCentre);
        });
    };

    CHECK (bitIdentical (run (false), run (true)));
}

TEST (pitch_bend_ignored_without_chromatic)
{
    const auto run = [] (bool bendFully)
    {
        Rig rig;
        rig.params.setMaster (MasterParam::SnareBuzz, 55.0f);
        rig.addSample (0);
        rig.addSample (kRimshotSlot);
        int step = 0;
        return renderPattern (rig, [bendFully, &step] (Rig& r)
        {
            if (bendFully)
                r.wheel ((step++ % 2 == 0) ? kWheelMax : kWheelMin);
        });
    };

    CHECK (bitIdentical (run (false), run (true)));
}

TEST (pitch_bend_matches_chromatic_note_on_every_slot)
{
    for (int slot = 0; slot < kNumVoices; ++slot)
    {
        const auto run = [slot] (int wheelValue, int midiNote)
        {
            Rig rig;
            rig.isolateChromatic (slot);
            rig.addSample (slot);
            rig.wheel (wheelValue);
            rig.note (midiNote);
            rig.render (4096);
            return rig.out;
        };

        const auto bentRoot  = run (kWheelMin, 60);
        const auto chromNote = run (kWheelCentre, 58);
        const auto plainRoot = run (kWheelCentre, 60);
        CHECK (bitIdentical (bentRoot, chromNote));
        CHECK (! bitIdentical (bentRoot, plainRoot));
        CHECK (allFinite (bentRoot));
    }

    // The sample layer alone follows the wheel too.
    const auto sampleOnly = [] (int wheelValue, int midiNote)
    {
        Rig rig;
        rig.isolateChromatic (kRimshotSlot);
        rig.addSample (kRimshotSlot);
        rig.params.setVoice (kRimshotSlot, VoiceParam::SampleMix, 100.0f);
        rig.wheel (wheelValue);
        rig.note (midiNote);
        rig.render (4096);
        return rig.out;
    };
    CHECK (bitIdentical (sampleOnly (kWheelMin, 60), sampleOnly (kWheelCentre, 58)));
    CHECK (! bitIdentical (sampleOnly (kWheelMin, 60), sampleOnly (kWheelCentre, 60)));
}

TEST (pitch_bend_recentre_before_note_keeps_old_tail)
{
    // Casal's order on one sample position: wheel back to centre, then the next NoteOn.
    Rig bent;
    bent.isolateChromatic (kRimshotSlot);
    bent.addSample (kRimshotSlot);
    bent.wheel (kWheelMin);
    bent.note (60);
    bent.render (400);
    bent.wheel (kWheelCentre);
    bent.note (60);
    bent.render (4096);

    // Same music written as notes: the old tail stays 2 st down and the new hit has no bend.
    Rig notes;
    notes.isolateChromatic (kRimshotSlot);
    notes.addSample (kRimshotSlot);
    notes.note (58);
    notes.render (400);
    notes.note (60);
    notes.render (4096);

    CHECK (bitIdentical (bent.out, notes.out));
}

TEST (pitch_bend_glide_is_smooth_and_arrives_exactly)
{
    const double rates[] = { 44100.0, 48000.0, 96000.0, 192000.0, 384000.0 };

    for (const double sr : rates)
    {
        const double coeff = BendGlide::coeffFor (sr);
        const float maxStep = static_cast<float> (4.0 * coeff) + 1.0e-6f;

        VoicePool<KickVoice> pool;
        pool.prepare (sr, 1u);
        VoiceControl ctrl;
        ctrl.decay01 = 1.0f;
        pool.trigger (0.9f, ctrl, true, 88.0f, 110.0f, 4000, 1.0f, 0.0f, true, -2.0f);
        const int follower = pool.bendFollower;
        CHECK (follower >= 0);
        const auto fu = static_cast<std::size_t> (follower);
        CHECK (pool.bend[fu].value() == -2.0f); // a new hit starts on the target

        const int frames = static_cast<int> (sr * 0.08);
        for (const float target : { 2.0f, -2.0f, 0.0f })
        {
            float previous = pool.bend[fu].value();
            float largestStep = 0.0f;
            bool finite = true;
            for (int i = 0; i < frames; ++i)
            {
                finite = finite && std::isfinite (pool.process (ctrl, target));
                const float current = pool.bend[fu].value();
                largestStep = std::max (largestStep, std::fabs (current - previous));
                previous = current;
            }
            CHECK (finite);
            CHECK (largestStep > 0.0f);
            CHECK (largestStep <= maxStep);
            CHECK (pool.bend[fu].value() == target); // exact arrival on the bend the voice applies
        }
    }

    // Through the engine, sweeping end to end while the voice sounds; toggling Chromatic is the same glide.
    Rig rig;
    rig.isolateChromatic (0);
    rig.addSample (0);
    rig.note (60);
    for (int i = 0; i < 40; ++i)
    {
        rig.wheel ((i % 2 == 0) ? kWheelMax : kWheelMin);
        rig.params.setVoice (0, VoiceParam::SampleChromatic, (i % 7 == 6) ? 0.0f : 1.0f);
        rig.render (200);
    }
    CHECK (allFinite (rig.out));
}

TEST (pitch_bend_only_latest_hit_follows)
{
    VoiceControl ctrl;
    ctrl.decay01 = 1.0f;

    VoicePool<PercVoice> pool;
    pool.prepare (kSr, 1u);
    pool.trigger (0.9f, ctrl, false, 88.0f, 110.0f, 4000, 0.5f, 0.0f, false, 1.5f);
    const auto first = static_cast<std::size_t> (pool.bendFollower);
    pool.trigger (0.9f, ctrl, false, 88.0f, 110.0f, 4000, 0.5f, 3.0f, false, -1.0f);
    const auto second = static_cast<std::size_t> (pool.bendFollower);
    CHECK (first != second);
    for (int i = 0; i < 64; ++i)
        pool.process (ctrl, 0.5f);
    CHECK (pool.bend[first].value() == 1.5f);
    CHECK (pool.bend[second].value() > -1.0f);

    // In-place retrigger (kick) is a new hit: it jumps to the target without a glide.
    VoicePool<KickVoice> kick;
    kick.prepare (kSr, 1u);
    kick.trigger (0.9f, ctrl, true, 88.0f, 110.0f, 4000, 1.0f, 0.0f, true, 2.0f);
    kick.process (ctrl, 2.0f);
    const int kickSub = kick.bendFollower;
    kick.trigger (0.9f, ctrl, true, 88.0f, 110.0f, 4000, 1.0f, 0.0f, true, 0.0f);
    CHECK (kick.bendFollower == kickSub);
    CHECK (kick.bend[static_cast<std::size_t> (kickSub)].value() == 0.0f);

    // Snare Buzz: exciting a sounding sub-voice changes nothing; claiming a free one is a new hit.
    VoicePool<SnareVoice, 4, 6> snare;
    snare.prepare (kSr, 1u);
    bool claimedFree = false;
    CHECK (snare.claimForExcite (Model::MClub, 1.25f, &claimedFree) != nullptr);
    CHECK (claimedFree);
    const int buzzSub = snare.bendFollower;
    CHECK (buzzSub >= 0);
    CHECK (snare.bend[static_cast<std::size_t> (buzzSub)].value() == 1.25f);

    snare.reset();
    snare.trigger (0.9f, ctrl, false, 88.0f, 441.0f, 4000, 0.58f, 0.0f, false, -0.5f);
    const int hitSub = snare.bendFollower;
    claimedFree = false;
    CHECK (snare.claimForExcite (Model::MClub, 2.0f, &claimedFree) != nullptr);
    CHECK (! claimedFree);
    CHECK (snare.bendFollower == hitSub);
    CHECK (snare.bend[static_cast<std::size_t> (hitSub)].value() == -0.5f);
}

TEST (pitch_bend_reset_and_channel_filter)
{
    // `before` leaves the wheel in some state; the hit then has to sound like `expectedNote`.
    const auto hitAfter = [] (int channelParam, auto&& before)
    {
        Rig rig;
        rig.isolateChromatic (kRimshotSlot);
        rig.params.setMidiChannel (channelParam);
        before (rig);
        rig.engine.noteOn (60, 0.9f, channelParam == 0 ? 1 : channelParam, rig.params);
        rig.render (2048);
        return rig.out;
    };

    const auto plain = hitAfter (0, [] (Rig&) {});
    const auto down  = hitAfter (0, [] (Rig& r) { r.wheel (kWheelMin); });
    CHECK (! bitIdentical (plain, down));

    // Omni: one value for the plugin, the last message of any channel wins.
    CHECK (bitIdentical (down, hitAfter (0, [] (Rig& r) { r.wheel (kWheelMax, 3); r.wheel (kWheelMin, 9); })));

    // CC 121 recentres; CC 120 / CC 123 leave the wheel alone; engine reset recentres.
    CHECK (bitIdentical (plain, hitAfter (0, [] (Rig& r) { r.wheel (kWheelMin); r.cc (121); })));
    CHECK (bitIdentical (plain, hitAfter (0, [] (Rig& r) { r.wheel (kWheelMin); r.engine.reset(); })));
    for (const int panic : { 120, 123 })
    {
        const auto afterPanic = [panic] (int wheelValue)
        {
            Rig rig;
            rig.isolateChromatic (kRimshotSlot);
            rig.wheel (wheelValue);
            rig.cc (panic);
            rig.note (60);
            rig.render (2048);
            return rig.out;
        };
        CHECK (! bitIdentical (afterPanic (kWheelMin), afterPanic (kWheelCentre)));
    }

    // Channel filter: only channel 2 moves or recentres the wheel.
    const auto plain2 = hitAfter (2, [] (Rig&) {});
    const auto down2  = hitAfter (2, [] (Rig& r) { r.wheel (kWheelMin, 2); });
    CHECK (! bitIdentical (plain2, down2));
    CHECK (bitIdentical (plain2, hitAfter (2, [] (Rig& r) { r.wheel (kWheelMin, 1); })));
    CHECK (bitIdentical (down2, hitAfter (2, [] (Rig& r) { r.wheel (kWheelMin, 2); r.cc (121, 1); })));
    CHECK (bitIdentical (plain2, hitAfter (2, [] (Rig& r) { r.wheel (kWheelMin, 2); r.cc (121, 2); })));
}
