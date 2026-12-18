#include "check.h"
#include "RezaFactoryKits.h"
#include "RezaRandomizer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

using namespace reza;

TEST (randomizer_bounded_musical_ranges_and_preserves_mix_routing)
{
    SmartRandomizer rnd;
    auto snap = factory_kits::byId ("classic-club")->build();
    snap.midiChannel = 5;
    snap.midiNotes[0] = 36;
    snap.outputBuses[0] = 1;
    snap.outputBuses[1] = 2;
    snap.samplePaths[0] = "/studio/my_kick.wav";
    snap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Volume))] = -3.5f;
    snap.values[static_cast<std::size_t> (voiceParamIndex (3, VoiceParam::Pan))] = 28.0f;
    snap.values[static_cast<std::size_t> (voiceParamIndex (4, VoiceParam::Mute))] = 1.0f;
    snap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleMix))] = 40.0f;
    snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Output))] = -1.5f;
    snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Mix))] = 80.0f;

    for (std::uint32_t seed = 1u; seed <= 40u; ++seed)
    {
        CHECK (rnd.randomizeKit (snap, "Classic Club", seed, true));
        CHECK (snap.isValid());

        // Mix & routing invariants must never be altered by Smart Randomize
        CHECK (snap.midiChannel == 5);
        CHECK (snap.outputBuses[0] == 1);
        CHECK (snap.outputBuses[1] == 2);
        CHECK (snap.samplePaths[0] == "/studio/my_kick.wav");
        CHECK (std::fabs (snap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Volume))] - (-3.5f)) < 1e-5f);
        CHECK (std::fabs (snap.values[static_cast<std::size_t> (voiceParamIndex (3, VoiceParam::Pan))] - 28.0f) < 1e-5f);
        CHECK (snap.values[static_cast<std::size_t> (voiceParamIndex (4, VoiceParam::Mute))] > 0.5f);
        CHECK (std::fabs (snap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleMix))] - 40.0f) < 1e-5f);
        CHECK (std::fabs (snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Output))] - (-1.5f)) < 1e-5f);
        CHECK (std::fabs (snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Mix))] - 80.0f) < 1e-5f);

        // Every voice must stay within its curated musical bounds
        for (int v = 0; v < kNumVoices; ++v)
        {
            const auto b = SmartRandomizer::boundsForVoice (v);
            const float tune  = snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Tune))];
            const float decay = snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Decay))];
            const float tone  = snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Tone))];
            const float punch = snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Punch))];
            const float drive = snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Drive))];
            const float filt  = snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Filter))];

            CHECK (static_cast<int> (snap.voiceModel (v)) >= 0 && static_cast<int> (snap.voiceModel (v)) < kNumModels);
            if (snap.voiceModel (v) == Model::MReza) // SYN: the Tune range of the slot profile
                CHECK (std::fabs (tune) <= synui::profileForSlot (v).diceTuneSt + 0.51f);
            else
                CHECK (tune >= b.tuneMin - 0.51f && tune <= b.tuneMax + 0.51f);
            CHECK (decay >= b.decayMin - 0.2f && decay <= b.decayMax + 0.2f);
            CHECK (tone  >= b.toneMin  - 0.2f && tone  <= b.toneMax  + 0.2f);
            CHECK (punch >= b.punchMin - 0.2f && punch <= b.punchMax + 0.2f);
            CHECK (drive >= b.driveMin - 0.2f && drive <= b.driveMax + 0.2f);
            CHECK (filt  >= -27.0f && filt <= 27.0f);
        }
    }
}

TEST (randomizer_respects_per_voice_lock_and_restores_exact_undo)
{
    SmartRandomizer rnd;
    CHECK (! rnd.canUndo());

    const auto orig = factory_kits::byId ("classic-club")->build();
    const std::string origName = "Classic Club";
    auto working = orig;

    // Lock Kick A (0), Snare A (1), and Ride (13)
    rnd.setVoiceLocked (0, true);
    rnd.setVoiceLocked (1, true);
    rnd.setVoiceLocked (13, true);
    CHECK (rnd.isVoiceLocked (0));
    CHECK (rnd.isVoiceLocked (1));
    CHECK (rnd.isVoiceLocked (13));
    CHECK (rnd.countLockedVoices() == 3);

    // Per-voice randomize on a locked voice must be rejected and leave state untouched
    CHECK (! rnd.randomizeVoice (working, origName, 0, 12345u, true));
    CHECK (! rnd.canUndo());

    // Whole-kit randomize must keep locked voices bit-for-bit identical while modifying unlocked voices
    CHECK (rnd.randomizeKit (working, origName, 77777u, true));
    CHECK (rnd.canUndo());

    const int lockedVoices[3] = { 0, 1, 13 };
    for (int lv : lockedVoices)
    {
        for (int p = 0; p < kParamsPerVoice; ++p)
        {
            const int idx = voiceParamIndex (lv, static_cast<VoiceParam> (p));
            CHECK (working.values[static_cast<std::size_t> (idx)] == orig.values[static_cast<std::size_t> (idx)]);
        }
    }

    int changedUnlockedCount = 0;
    for (int v = 0; v < kNumVoices; ++v)
    {
        if (rnd.isVoiceLocked (v))
            continue;
        for (int p = 0; p < kParamsPerVoice; ++p)
        {
            const int idx = voiceParamIndex (v, static_cast<VoiceParam> (p));
            if (std::fabs (working.values[static_cast<std::size_t> (idx)] - orig.values[static_cast<std::size_t> (idx)]) > 1e-5f)
            {
                ++changedUnlockedCount;
                break;
            }
        }
    }
    CHECK (changedUnlockedCount >= 10);

    // Undo must restore the exact pre-randomize snapshot and kit name
    KitSnapshot restored = KitSnapshot::makeDefault();
    std::string restoredName = "Other";
    CHECK (rnd.undo (restored, restoredName));
    CHECK (! rnd.canUndo());
    CHECK (restoredName == origName);
    for (int i = 0; i < kTotalParams; ++i)
        CHECK (restored.values[static_cast<std::size_t> (i)] == orig.values[static_cast<std::size_t> (i)]);

    // Per-voice randomize on unlocked voice (2: Clap) changes only voice 2 and supports Undo
    working = orig;
    CHECK (rnd.randomizeVoice (working, origName, 2, 99999u, true));
    CHECK (rnd.canUndo());
    for (int v = 0; v < kNumVoices; ++v)
    {
        if (v == 2)
            continue;
        for (int p = 0; p < kParamsPerVoice; ++p)
        {
            const int idx = voiceParamIndex (v, static_cast<VoiceParam> (p));
            CHECK (working.values[static_cast<std::size_t> (idx)] == orig.values[static_cast<std::size_t> (idx)]);
        }
    }
    CHECK (rnd.undo (restored, restoredName));
    CHECK (restoredName == origName);
    for (int i = 0; i < kTotalParams; ++i)
        CHECK (restored.values[static_cast<std::size_t> (i)] == orig.values[static_cast<std::size_t> (i)]);

    // Locking all 16 voices makes randomizeKit return false without modifying state
    for (int v = 0; v < kNumVoices; ++v)
        rnd.setVoiceLocked (v, true);
    CHECK (! rnd.randomizeKit (working, origName, 55555u, true));
}

TEST (randomizer_sculpt_by_family_is_sparse_bounded_and_neutral_when_off)
{
    // The dice turns SCULPT on with a per-family probability, never on every voice, inside the
    // family ranges; off means every SCULPT knob at its default (bit-exact bypass), whatever the kit had before.
    SmartRandomizer rnd;
    auto snap = factory_kits::byId ("classic-club")->build();
    for (int v = 0; v < kNumVoices; ++v) // start from a kit with SCULPT on everywhere
        snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::SculptExcite))] = 90.0f;

    const auto value = [&] (int v, VoiceParam p) { return snap.values[static_cast<std::size_t> (voiceParamIndex (v, p))]; };
    const auto within = [] (float x, SmartRandomizer::SculptRange r) { return r.hi > 0.0f && x >= r.lo - 0.51f && x <= r.hi + 0.51f; };

    constexpr int kSeeds = 400;
    std::array<int, kNumVoices> onCount {};
    int maxOnPerKit = 0;
    for (std::uint32_t seed = 1u; seed <= static_cast<std::uint32_t> (kSeeds); ++seed)
    {
        CHECK (rnd.randomizeKit (snap, "Classic Club", seed, false));
        CHECK (snap.isValid());
        int onInKit = 0;
        for (int v = 0; v < kNumVoices; ++v)
        {
            const auto b = SmartRandomizer::sculptBoundsForVoice (v);
            const float colorAmt = value (v, VoiceParam::SculptColorAmount);
            const int filterMode = static_cast<int> (value (v, VoiceParam::SculptFilterMode));
            const float snapAmt = value (v, VoiceParam::SculptSnap);
            const float excite = value (v, VoiceParam::SculptExcite);
            const bool on = colorAmt > 0.0f || filterMode != 0 || snapAmt > 0.0f || excite > 0.0f;
            if (! on)
            {
                for (auto p : kVoiceSculptParams)
                    CHECK (value (v, p) == kVoiceParamDescs[static_cast<std::size_t> (p)].defaultVal);
                continue;
            }
            ++onInKit;
            ++onCount[static_cast<std::size_t> (v)];
            if (colorAmt > 0.0f)
                CHECK (within (colorAmt, b.color[static_cast<std::size_t> (value (v, VoiceParam::SculptColorMode))]));
            if (filterMode != 0)
            {
                CHECK (filterMode == b.filterMode);
                CHECK (within (value (v, VoiceParam::SculptCutoff), b.cutoff));
                CHECK (within (value (v, VoiceParam::SculptEnv), b.env));
                CHECK (within (value (v, VoiceParam::SculptReso), b.reso));
            }
            if (snapAmt > 0.0f)
            {
                CHECK (within (snapAmt, b.snap));
                CHECK (snapAmt <= 45.5f); // club zone only
                CHECK (within (value (v, VoiceParam::SculptSnapFreq), b.snapFreq));
            }
            if (excite > 0.0f)
            {
                CHECK (within (excite, b.excite));
                CHECK (within (value (v, VoiceParam::SculptFocus), b.focus));
            }
        }
        maxOnPerKit = std::max (maxOnPerKit, onInKit);
    }
    CHECK (maxOnPerKit < kNumVoices);
    for (int v = 0; v < kNumVoices; ++v)
    {
        const double share = static_cast<double> (onCount[static_cast<std::size_t> (v)]) / kSeeds;
        const double expected = SmartRandomizer::sculptBoundsForVoice (v).pOn;
        CHECK (expected > 0.0 && expected <= 0.5);
        CHECK (std::fabs (share - expected) < 0.1);
    }

    // The same seed gives the same SCULPT (the dice stays reproducible).
    auto a = factory_kits::byId ("classic-club")->build();
    auto b = a;
    SmartRandomizer r1, r2;
    CHECK (r1.randomizeKit (a, "Classic Club", 4242u, true));
    CHECK (r2.randomizeKit (b, "Classic Club", 4242u, true));
    for (std::size_t i = 0; i < a.values.size(); ++i)
        CHECK (a.values[i] == b.values[i]);
}

TEST (randomizer_syn_follows_the_profile_ranges_and_mode_weights)
{
    SmartRandomizer rnd;
    std::array<int, kNumModels> models {};
    std::array<std::array<int, 4>, kNumVoices> modes {};
    for (std::uint32_t seed = 1u; seed <= 600u; ++seed)
    {
        auto snap = factory_kits::byId ("classic-club")->build();
        CHECK (rnd.randomizeKit (snap, "Classic Club", seed, false));
        CHECK (snap.isValid());
        for (int v = 0; v < kNumVoices; ++v)
        {
            const auto model = snap.voiceModel (v);
            ++models[static_cast<std::size_t> (model)];
            if (model != Model::MReza)
                continue;
            const auto& profile = synui::profileForSlot (v);
            const float tune = snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Tune))];
            CHECK (std::fabs (tune) <= profile.diceTuneSt + 0.01f);
            const int mod = static_cast<int> (snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::SynMod))]);
            CHECK (mod >= 0 && mod < 4);
            CHECK (profile.diceModeWeights[static_cast<std::size_t> (mod)] > 0.0f); // a zero weight is never drawn
            ++modes[static_cast<std::size_t> (v)][static_cast<std::size_t> (mod)];
        }
    }
    CHECK (models[static_cast<std::size_t> (Model::MReza)] > 600); // about one engine in five of 9600 voices
    // Kick A: Drop is the family mode (weight 1 against 0,25 or less of the others)
    const auto& kick = modes[0];
    CHECK (kick[0] > kick[1] && kick[0] > kick[2] && kick[0] > kick[3]);
    // Cowbell: Sine (metal) beats Rise
    const auto& cow = modes[12];
    CHECK (cow[2] > cow[1]);
}
