#include "check.h"
#include "dsp/DrumEngine.h"
#include "audit/KitAudit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

using namespace reza;
using namespace reza::dsp;

// Slots that sleep. The reference for every tail test is the same engine with sleep off,
// which runs all 16 slots every sample as before slot sleep; the two renders must stay within -120 dBFS.

namespace
{

constexpr double kSr = 48000.0;
constexpr int kBuses = DrumEngine::kNumOutputBuses;
constexpr float kTailTolerance = 1.0e-6f; // -120 dBFS, the sleep threshold

struct Hit { long long at; int voice; float vel; };

struct Rig
{
    std::unique_ptr<DrumEngine> engine = std::make_unique<DrumEngine>();
    std::array<std::vector<float>, kBuses> l, r;
    std::array<float*, kBuses> pl {}, pr {};

    Rig (bool sleep, int block)
    {
        engine->setSlotSleepEnabled (sleep);
        engine->prepare (kSr);
        for (int b = 0; b < kBuses; ++b)
        {
            const auto bu = static_cast<std::size_t> (b);
            l[bu].assign (static_cast<std::size_t> (block), 0.0f);
            r[bu].assign (static_cast<std::size_t> (block), 0.0f);
            pl[bu] = l[bu].data();
            pr[bu] = r[bu].data();
        }
    }
};

/** Renders the same hits through a sleeping and a non-sleeping engine, segmented at each hit like processBlock.
 *  Returns the largest difference on any bus and sample; `asleepAtEnd` gets the sleeping engine's count. */
float maxSleepDifference (const ParamBank& p, std::vector<Hit> hits, double seconds, int& asleepAtEnd)
{
    constexpr int kBlock = 512;
    Rig on (true, kBlock), off (false, kBlock);
    std::sort (hits.begin(), hits.end(), [] (const Hit& a, const Hit& b) { return a.at < b.at; });

    const auto total = static_cast<long long> (seconds * kSr);
    std::size_t next = 0;
    float worst = 0.0f;
    for (long long pos = 0; pos < total; pos += kBlock)
    {
        int s = 0;
        while (s < kBlock)
        {
            while (next < hits.size() && hits[next].at == pos + s)
            {
                on.engine->triggerVoice (hits[next].voice, hits[next].vel, p);
                off.engine->triggerVoice (hits[next].voice, hits[next].vel, p);
                ++next;
            }
            int end = kBlock;
            if (next < hits.size() && hits[next].at < pos + kBlock)
                end = static_cast<int> (hits[next].at - pos);
            if (end <= s)
                end = s + 1;
            on.engine->processBlockMulti (on.pl.data(), on.pr.data(), kBuses, s, end - s, p);
            off.engine->processBlockMulti (off.pl.data(), off.pr.data(), kBuses, s, end - s, p);
            s = end;
        }
        for (std::size_t b = 0; b < static_cast<std::size_t> (kBuses); ++b)
            for (std::size_t i = 0; i < static_cast<std::size_t> (kBlock); ++i)
                worst = std::max ({ worst, std::fabs (on.l[b][i] - off.l[b][i]), std::fabs (on.r[b][i] - off.r[b][i]) });
    }
    asleepAtEnd = on.engine->numSlotsAsleep();
    return worst;
}

/** Each of the 16 slots on its own Direct Out, so a cut tail cannot hide under another voice in Main. */
void directOuts (ParamBank& p)
{
    for (int v = 0; v < kNumVoices; ++v)
        p.setOutputBus (v, v + 1);
}

long long at (double seconds) { return static_cast<long long> (std::lround (seconds * kSr)); }

} // namespace

TEST (slot_sleep_kit_without_hits_reaches_16_sleeping_slots)
{
    ParamBank p;
    Rig rig (true, 512);
    CHECK (rig.engine->numSlotsAsleep() == 0); // slots start awake, like after a hit...
    for (int blk = 0; blk < 3; ++blk)
        rig.engine->processBlockMulti (rig.pl.data(), rig.pr.data(), kBuses, 0, 512, p);
    CHECK (rig.engine->numSlotsAsleep() == 0);
    rig.engine->processBlockMulti (rig.pl.data(), rig.pr.data(), kBuses, 0, 512, p);
    CHECK (rig.engine->numSlotsAsleep() == kNumVoices); // ...and sleep after 2048 silent samples

    for (int v = 0; v < kNumVoices; ++v)
        rig.engine->triggerVoice (v, 1.0f, p);
    CHECK (rig.engine->numSlotsAsleep() == 0);

    // Every default voice dies within 10 s; then 2048 quiet samples put each slot to sleep.
    for (int blk = 0; blk < static_cast<int> (10.0 * kSr / 512); ++blk)
        rig.engine->processBlockMulti (rig.pl.data(), rig.pr.data(), kBuses, 0, 512, p);
    CHECK (rig.engine->numSlotsAsleep() == kNumVoices);
    for (std::size_t b = 0; b < static_cast<std::size_t> (kBuses); ++b)
        for (std::size_t i = 0; i < 512; ++i)
            CHECK (rig.l[b][i] == 0.0f && rig.r[b][i] == 0.0f);
}

TEST (slot_sleep_hit_wakes_its_slot_on_the_same_sample)
{
    ParamBank p;
    directOuts (p);
    for (int v = 0; v < kNumVoices; ++v)
    {
        Rig on (true, 64), off (false, 64);
        for (int blk = 0; blk < 33; ++blk) // 2112 silent samples: every slot of `on` falls asleep
        {
            on.engine->processBlockMulti (on.pl.data(), on.pr.data(), kBuses, 0, 64, p);
            off.engine->processBlockMulti (off.pl.data(), off.pr.data(), kBuses, 0, 64, p);
        }
        CHECK (on.engine->numSlotsAsleep() == kNumVoices);
        on.engine->triggerVoice (v, 0.9f, p);
        off.engine->triggerVoice (v, 0.9f, p);
        CHECK (! on.engine->isSlotAsleep (v));
        CHECK (on.engine->numSlotsAsleep() == kNumVoices - 1);

        on.engine->processBlockMulti (on.pl.data(), on.pr.data(), kBuses, 0, 64, p);
        off.engine->processBlockMulti (off.pl.data(), off.pr.data(), kBuses, 0, 64, p);
        const auto bu = static_cast<std::size_t> (v + 1);
        for (std::size_t i = 0; i < 64; ++i)
            CHECK (on.l[bu][i] == off.l[bu][i] && on.r[bu][i] == off.r[bu][i]); // the first sample already sounds
    }
}

TEST (slot_sleep_snare_buzz_and_choke_wake_correctly)
{
    // Snare Buzz: a kick wakes the sleeping Snare A through its wires.
    {
        ParamBank p;
        directOuts (p);
        p.setMaster (MasterParam::SnareBuzz, 100.0f);
        Rig rig (true, 64);
        for (int blk = 0; blk < 33; ++blk)
            rig.engine->processBlockMulti (rig.pl.data(), rig.pr.data(), kBuses, 0, 64, p);
        CHECK (rig.engine->isSlotAsleep (1));
        rig.engine->triggerVoice (0, 1.0f, p);
        CHECK (! rig.engine->isSlotAsleep (0));
        CHECK (! rig.engine->isSlotAsleep (1));

        int asleep = 0;
        const float d = maxSleepDifference (p, { { at (0.0), 0, 1.0f }, { at (1.5), 0, 0.8f }, { at (4.0), 5, 1.0f } }, 6.0, asleep);
        CHECK (d <= kTailTolerance);
    }

    // Choke: open hat cut by the closed hat, crash cut by the ride, with sleep in between hits.
    {
        ParamBank p;
        directOuts (p);
        p.setChokeGroup (3, 1);
        p.setChokeGroup (4, 1);
        p.setChokeGroup (7, 2);
        p.setChokeGroup (13, 2);
        int asleep = 0;
        const float d = maxSleepDifference (p,
                                            { { at (0.0), 4, 1.0f }, { at (0.3), 3, 0.7f }, { at (2.0), 4, 0.9f },
                                              { at (2.05), 3, 0.6f }, { at (3.0), 7, 1.0f }, { at (3.4), 13, 0.8f },
                                              { at (6.0), 3, 0.7f }, { at (6.0), 4, 0.7f } },
                                            8.0, asleep);
        CHECK (d <= kTailTolerance);
        CHECK (asleep == kNumVoices);
    }
}

TEST (slot_sleep_comp_and_resonant_filter_tails_are_not_cut_above_minus_120_dbfs)
{
    ParamBank p;
    directOuts (p);
    for (int v = 0; v < kNumVoices; ++v)
    {
        p.setVoice (v, VoiceParam::Decay, 90.0f);
        p.setVoice (v, VoiceParam::CompThresh, -42.0f); // the most reduction the comp can do, and full makeup
        p.setVoice (v, VoiceParam::CompRatio, 12.0f);
        p.setVoice (v, VoiceParam::CompMakeup, 12.0f);
        p.setVoice (v, VoiceParam::EqLow, 12.0f);
        p.setVoice (v, VoiceParam::EqHigh, 12.0f);
        p.setVoice (v, VoiceParam::SculptFilterMode, 2.0f); // BP
        p.setVoice (v, VoiceParam::SculptCutoff, 400.0f);
        p.setVoice (v, VoiceParam::SculptReso, 100.0f);
        p.setVoice (v, VoiceParam::SculptEnv, 80.0f);
        p.setVoice (v, VoiceParam::Filter, (v % 2 == 0) ? -60.0f : 60.0f);
        p.setVoice (v, VoiceParam::RoomSend, 40.0f);
    }

    std::vector<Hit> hits;
    for (int v = 0; v < kNumVoices; ++v)
    {
        hits.push_back ({ at (0.05 * v), v, 1.0f });
        hits.push_back ({ at (7.0 + 0.05 * v), v, 0.5f }); // long after each slot fell asleep
        hits.push_back ({ at (7.12 + 0.05 * v), v, 1.0f }); // and once more while it still rings
    }
    int asleep = 0;
    const float d = maxSleepDifference (p, hits, 16.0, asleep);
    CHECK (d <= kTailTolerance);
    CHECK (asleep == kNumVoices);
}

TEST (slow_slot_sleep_every_library_kit_plays_its_pattern_within_minus_120_dbfs)
{
    const auto kits = audit::collectKits (std::string (REZA_SOURCE_DIR) + "/library");
    CHECK (! kits.empty());

    // The pattern of the per-kit CPU bench at 120 BPM, then two bars of silence and one bar more: slots sleep and wake.
    const long long step = at (0.125);
    std::vector<Hit> hits;
    auto bar = [&] (int firstStep)
    {
        for (int k = 0; k < 16; ++k)
        {
            const long long t = static_cast<long long> (firstStep + k) * step;
            if (k % 4 == 0) hits.push_back ({ t, 0, 0.95f });
            if (k == 4 || k == 12) { hits.push_back ({ t, 1, 0.9f }); hits.push_back ({ t, 2, 0.8f }); }
            if (k % 2 == 0) hits.push_back ({ t, 3, 0.6f });
            if (k == 14) hits.push_back ({ t, 4, 0.7f });
            if (k == 7 || k == 10) hits.push_back ({ t, 6, 0.6f });
            if (k == 11) hits.push_back ({ t, 5, 0.7f });
        }
    };
    bar (0);
    bar (16);
    hits.push_back ({ 0, 7, 0.7f });
    bar (64);

    for (const auto& kit : kits)
    {
        CHECK (kit.valid);
        ParamBank p;
        p.applySnapshot (kit.snap);
        // Each slot on its Direct Out: the -120 dBFS threshold is at the strip output. Through Main the same
        // difference would come out lifted by the kit's Master Buss (drive, glue makeup), which does not sleep.
        directOuts (p);
        int asleep = 0;
        const float d = maxSleepDifference (p, hits, 14.0, asleep);
        if (d > kTailTolerance)
            std::printf ("  %s: sleep moves the output by %.1f dBFS\n", kit.name.c_str(), 20.0 * std::log10 (d));
        CHECK (d <= kTailTolerance);
    }
}
