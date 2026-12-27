#include "check.h"
#include "dsp/DrumEngine.h"
#include "dsp/RoomDuck.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

using namespace reza;
using namespace reza::dsp;

// Internal Kick -> Room sidechain ("Room Duck").

namespace
{

constexpr int kKickA  = 0;
constexpr int kSnareA = 1;

struct DuckRender
{
    std::array<std::vector<float>, 3> l, r; // bus 0 = room return through a neutral MasterBus, 1 = kick, 2 = snare
    float minGain = 1.0f;
    float maxGainStep = 0.0f;
};

struct Hit { double t; int voice; float vel; };

/** Kick on Direct Out 1, snare on Direct Out 2: bus 0 carries only the room return (kicks stay dry, room_send 0). */
void setupDuckParams (ParamBank& p, float duckPct)
{
    p.setMaster (MasterParam::Humanize, 0.0f);
    p.setMaster (MasterParam::Glue, 0.0f);
    p.setMaster (MasterParam::Drive, 0.0f);
    p.setMaster (MasterParam::Transients, 0.0f);
    p.setMaster (MasterParam::Boom, 0.0f);
    p.setMaster (MasterParam::Tilt, 0.0f);
    p.setMaster (MasterParam::Mix, 100.0f);
    p.setMaster (MasterParam::SoftClip, 0.0f);
    p.setMaster (MasterParam::SnareBuzz, 0.0f);
    p.setMaster (MasterParam::RoomSize, 75.0f);
    p.setMaster (MasterParam::RoomReturn, 60.0f);
    p.setMaster (MasterParam::RoomDuck, duckPct);
    for (int v = 0; v < kNumVoices; ++v)
        p.setVoice (v, VoiceParam::Humanize, 0.0f);
    p.setVoice (kKickA, VoiceParam::Decay, 20.0f);
    p.setVoice (kKickA, VoiceParam::RoomSend, 0.0f);
    p.setVoice (kSnareA, VoiceParam::RoomSend, 80.0f);
    p.setOutputBus (kKickA, 1);
    p.setOutputBus (kSnareA, 2);
}

DuckRender renderPattern (double sr, float duckPct, const std::vector<Hit>& hits, double seconds)
{
    ParamBank params;
    setupDuckParams (params, duckPct);
    const auto engOwner = std::make_unique<DrumEngine>();
    DrumEngine& eng = *engOwner;
    eng.prepare (sr);
    const auto n = static_cast<std::size_t> (sr * seconds);
    DuckRender out;
    for (int b = 0; b < 3; ++b)
    {
        out.l[static_cast<std::size_t> (b)].assign (n, 0.0f);
        out.r[static_cast<std::size_t> (b)].assign (n, 0.0f);
    }
    float* pl[3] = { out.l[0].data(), out.l[1].data(), out.l[2].data() };
    float* pr[3] = { out.r[0].data(), out.r[1].data(), out.r[2].data() };

    float prevGain = 1.0f;
    for (std::size_t i = 0; i < n; ++i)
    {
        for (const auto& h : hits)
            if (static_cast<std::size_t> (std::lround (h.t * sr)) == i)
                eng.triggerVoice (h.voice, h.vel, params);
        eng.processBlockMulti (pl, pr, 3, static_cast<int> (i), 1, params);
        const float g = eng.getRoomDuckGain();
        out.minGain = std::min (out.minGain, g);
        out.maxGainStep = std::max (out.maxGainStep, std::fabs (g - prevGain));
        prevGain = g;
    }
    return out;
}

std::vector<Hit> snareBed (double kickAt, float kickVel)
{
    std::vector<Hit> hits;
    for (int k = 0; k < 13; ++k)
        hits.push_back ({ 0.125 * k, kSnareA, 0.9f });
    if (kickAt >= 0.0)
        hits.push_back ({ kickAt, kKickA, kickVel });
    return hits;
}

double windowRmsDb (const DuckRender& d, double sr, double t0, double t1)
{
    const auto a = static_cast<std::size_t> (t0 * sr);
    const auto b = std::min (d.l[0].size(), static_cast<std::size_t> (t1 * sr));
    double acc = 0.0;
    for (std::size_t i = a; i < b; ++i)
        acc += 0.5 * (static_cast<double> (d.l[0][i]) * d.l[0][i] + static_cast<double> (d.r[0][i]) * d.r[0][i]);
    return 10.0 * std::log10 (acc / static_cast<double> (std::max<std::size_t> (1, b - a)) + 1.0e-20);
}

} // namespace

TEST (room_duck_unit_exact_bypass_and_safety)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        RoomDuck duck;
        duck.prepare (sr);

        // 1. Room Duck 0: the return passes bit for bit, even with a full-scale kick on the detector.
        for (int i = 0; i < 4096; ++i)
        {
            const float x = 0.37f * std::sin (0.013f * static_cast<float> (i));
            float l = x, r = -x;
            duck.process (0.9f, -0.9f, 0.0f, l, r);
            CHECK (l == x && r == -x);
        }

        // 2. 100 %: a loud kick pulls the gain down to about -15 dB, without steps that would click.
        float minGain = 1.0f, prev = 1.0f, maxStep = 0.0f;
        const int kickLen = static_cast<int> (sr * 0.05);
        for (int i = 0; i < kickLen; ++i)
        {
            float l = 0.5f, r = 0.5f;
            const float kick = 0.8f * std::sin (kTwoPi * 50.0f * static_cast<float> (i) / static_cast<float> (sr));
            duck.process (kick, kick, 1.0f, l, r);
            CHECK (std::isfinite (l) && std::isfinite (r));
            const float g = duck.currentGain();
            minGain = std::min (minGain, g);
            maxStep = std::max (maxStep, std::fabs (g - prev));
            prev = g;
        }
        CHECK (minGain < dbToGain (-13.0f));
        CHECK (minGain > dbToGain (-15.5f));
        CHECK (maxStep < 0.05f);

        // 3. Recovery after the kick: back to unity (15 dB of reduction released with a 120 ms time constant).
        for (int i = 0; i < static_cast<int> (sr * 1.2); ++i)
        {
            float l = 0.5f, r = 0.5f;
            duck.process (0.0f, 0.0f, 1.0f, l, r);
        }
        CHECK (duck.currentGain() > 0.999f);

        // 4. NaN / Inf on the detector or the duck amount never reach the output.
        for (int i = 0; i < 256; ++i)
        {
            float l = 0.3f, r = 0.3f;
            const float bad = (i % 2) ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
            duck.process (bad, bad, (i % 3) ? 1.0f : bad, l, r);
            CHECK (std::isfinite (l) && std::isfinite (r));
            CHECK (std::isfinite (duck.currentGain()));
        }

        // 5. Back to 0: once the 10 ms smoothing settles, the bypass is exact again.
        for (int i = 0; i < static_cast<int> (sr * 0.1); ++i)
        {
            float l = 0.2f, r = 0.2f;
            duck.process (0.9f, 0.9f, 0.0f, l, r);
        }
        for (int i = 0; i < 512; ++i)
        {
            float l = 0.2f, r = -0.1f;
            duck.process (0.9f, 0.9f, 0.0f, l, r);
            CHECK (l == 0.2f && r == -0.1f);
        }
    }
}

TEST (room_duck_engine_zero_is_bit_exact_and_ducks_only_the_return)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        // At 0 % the kick (dry, on its own Direct Out) cannot touch the room return: bus 0 is identical with or without it.
        const auto withKick0 = renderPattern (sr, 0.0f, snareBed (0.5, 1.0f), 1.0);
        const auto noKick0   = renderPattern (sr, 0.0f, snareBed (-1.0, 1.0f), 1.0);
        CHECK (withKick0.l[0] == noKick0.l[0]);
        CHECK (withKick0.r[0] == noKick0.r[0]);
        CHECK (withKick0.minGain == 1.0f);

        // At 100 % the kick ducks the return, but never the snare's own channel (bus 2) nor the kick (bus 1).
        const auto withKick100 = renderPattern (sr, 100.0f, snareBed (0.5, 1.0f), 1.0);
        CHECK (withKick100.l[0] != withKick0.l[0]);
        CHECK (withKick100.l[1] == withKick0.l[1]);
        CHECK (withKick100.l[2] == withKick0.l[2]);
        CHECK (withKick100.r[2] == withKick0.r[2]);
    }
}

TEST (room_duck_engine_ducks_on_kick_recovers_and_follows_velocity)
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const double kickAt = 0.5;
        const auto off  = renderPattern (sr, 0.0f,   snareBed (kickAt, 1.0f), 1.6);
        const auto full = renderPattern (sr, 100.0f, snareBed (kickAt, 1.0f), 1.6);
        const auto soft = renderPattern (sr, 100.0f, snareBed (kickAt, 0.25f), 1.6);

        // 1. During the kick the room drops clearly (window right after the attack).
        const double duckDb = windowRmsDb (full, sr, kickAt + 0.006, kickAt + 0.060) - windowRmsDb (off, sr, kickAt + 0.006, kickAt + 0.060);
        CHECK (duckDb < -8.0);

        // 2. Before the kick nothing changes, and well after it the room is back (within 0.5 dB).
        CHECK (std::fabs (windowRmsDb (full, sr, 0.10, kickAt - 0.01) - windowRmsDb (off, sr, 0.10, kickAt - 0.01)) < 1.0e-6);
        const double recDb = windowRmsDb (full, sr, 1.30, 1.55) - windowRmsDb (off, sr, 1.30, 1.55);
        CHECK (std::fabs (recDb) < 0.5);

        // 3. Automatic depth: a soft kick ducks less than a velocity-127 one, and the loud one nears the 15 dB ceiling.
        const float fullDb = 20.0f * std::log10 (full.minGain);
        const float softDb = 20.0f * std::log10 (soft.minGain);
        CHECK (fullDb < -12.0f);
        CHECK (softDb > fullDb + 3.0f);
        CHECK (softDb < -0.1f);

        // 4. Smooth gain (no clicks), no NaN / Inf, and no DC on the ducked return.
        CHECK (full.maxGainStep < 0.05f);
        double mean = 0.0;
        for (std::size_t b = 0; b < 3; ++b)
            for (std::size_t i = 0; i < full.l[b].size(); ++i)
                CHECK (std::isfinite (full.l[b][i]) && std::isfinite (full.r[b][i]));
        for (std::size_t i = 0; i < full.l[0].size(); ++i)
            mean += 0.5 * (full.l[0][i] + full.r[0][i]);
        mean /= static_cast<double> (full.l[0].size());
        CHECK (std::fabs (mean) < 1.0e-3);
    }
}
