// Low, Mid and High are one tom voice with three registers, in every engine.

#include "check.h"
#include "dsp/TomVoice.h"
#include "voice_test_tools.h"

using namespace reza;
using namespace reza::dsp;
using namespace reza::test;

namespace
{

constexpr std::array<TomRegister, 3> kRegisters {{ TomRegister::Low, TomRegister::Mid, TomRegister::High }};
constexpr std::uint32_t kSeed = 15u;

VoiceControl tomControl (Model m, float decay = 0.5f)
{
    VoiceControl c;
    c.model = m;
    c.decay01 = decay;
    c.humanize01 = 0.0f;
    return c;
}

TomVoice makeTom (TomRegister reg, double sr)
{
    TomVoice tom (reg);
    tom.prepare (sr, kSeed);
    return tom;
}

std::vector<float> hit (TomRegister reg, const VoiceControl& c, double sr, float velocity = 1.0f, double seconds = 1.5)
{
    auto tom = makeTom (reg, sr);
    tom.trigger (velocity, c);
    return run (tom, c, sr, seconds);
}

/** Frequency of the strongest line near `hz`, Hann window from 10 to 260 ms. */
double lineHz (const std::vector<float>& x, double sr, double hz)
{
    const auto start = static_cast<std::size_t> (0.010 * sr);
    const auto len = static_cast<std::size_t> (0.250 * sr);
    double best = 0.0, bestHz = 0.0;
    for (double f = hz * 0.90; f < hz * 1.10; f += hz * 0.0005)
    {
        std::complex<double> acc;
        for (std::size_t i = 0; i < len; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * M_PI * static_cast<double> (i) / static_cast<double> (len));
            acc += w * static_cast<double> (x[start + i]) * std::polar (1.0, -2.0 * M_PI * f * static_cast<double> (i) / sr);
        }
        if (std::abs (acc) > best)
        {
            best = std::abs (acc);
            bestHz = f;
        }
    }
    return bestHz;
}

struct HitSummary
{
    double r50 = 0.0, crest = 0.0, subShare = 0.0, highShare = 0.0, lengthMs = 0.0;
};

/** Mean of 8 separate hits, with the family bands. */
HitSummary summary (TomRegister reg, const VoiceControl& c, double sr)
{
    constexpr int kHits = 8;
    HitSummary s;
    auto tom = makeTom (reg, sr);
    double sub = 0.0, high = 0.0, total = 0.0;
    for (int i = 0; i < kHits; ++i)
    {
        tom.trigger (1.0f, c);
        std::vector<float> x;
        while (tom.isActive() && x.size() < static_cast<std::size_t> (3.0 * sr))
            x.push_back (tom.process (c));
        CHECK (! tom.isActive());
        s.lengthMs += 1000.0 * static_cast<double> (x.size()) / sr / kHits;
        x.resize (static_cast<std::size_t> (1.5 * sr));
        const auto bands = bandEnergies (x, sr, std::array<double, 4> {{ 20.0, 120.0, 4000.0, 20000.0 }});
        sub += bands[0];
        high += bands[2];
        total += bands[0] + bands[1] + bands[2];
        const double r50 = r50Db (x, sr);
        s.r50 += r50 / kHits;
        s.crest += (toDb (peakIn (x, 0, x.size())) - r50) / kHits;
    }
    s.subShare = sub / total;
    s.highShare = high / total;
    return s;
}

/** Likeness of the stick noise of two hits: correlation of their high end in the first 10 ms. */
double stickLikeness (const std::vector<float>& a, const std::vector<float>& b, double sr)
{
    const auto da = clickDetector (a), db = clickDetector (b);
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (std::size_t i = 4; i < static_cast<std::size_t> (0.010 * sr); ++i)
    {
        ab += static_cast<double> (da[i]) * static_cast<double> (db[i]);
        aa += static_cast<double> (da[i]) * static_cast<double> (da[i]);
        bb += static_cast<double> (db[i]) * static_cast<double> (db[i]);
    }
    return ab / std::sqrt (aa * bb);
}

} // namespace

TEST (tom_base_tuning_of_the_three_registers)
{
    // CLUB toms use analog-style tom frequencies rather than equal-temperament semitones.
    CHECK (TomVoice::baseFreqHz (Model::MClub, TomRegister::Low) == 84.20f);
    CHECK (TomVoice::baseFreqHz (Model::MClub, TomRegister::Mid) == 109.20f);
    CHECK (TomVoice::baseFreqHz (Model::MClub, TomRegister::High) == 139.80f);
    // WARM toms use the pitch the sweep settles on (library/engines/warm.xml).
    CHECK (TomVoice::baseFreqHz (Model::MWarm, TomRegister::Low) == 93.5f);
    CHECK (TomVoice::baseFreqHz (Model::MWarm, TomRegister::Mid) == 134.5f);
    CHECK (TomVoice::baseFreqHz (Model::MWarm, TomRegister::High) == 183.0f);
    // Every engine keeps Low < Mid < High.
    for (int m = 0; m < kNumModels; ++m)
    {
        const auto model = static_cast<Model> (m);
        CHECK (TomVoice::baseFreqHz (model, TomRegister::Low) < TomVoice::baseFreqHz (model, TomRegister::Mid));
        CHECK (TomVoice::baseFreqHz (model, TomRegister::Mid) < TomVoice::baseFreqHz (model, TomRegister::High));
    }
}

TEST (slow_tom_fundamental_is_the_base_of_its_register)
{
    for (const double sr : kRates)
        for (int m = 0; m < kNumModels; ++m)
            for (const auto reg : kRegisters)
            {
                VoiceControl c = tomControl (static_cast<Model> (m), 1.0f);
                c.tone01 = 0.0f;
                c.gearPitchDepth = 0.0f;
                const double base = static_cast<double> (TomVoice::baseFreqHz (c.model, reg));
                CHECK (std::fabs (lineHz (hit (reg, c, sr), sr, base) / base - 1.0) < 0.004); // 7 cents
            }
}

TEST (slow_mid_tom_sits_between_low_and_high_in_level_crest_bands_and_decay)
{
    for (const double sr : kRates)
        for (const float decay : { 0.2f, 0.5f, 0.9f })
        {
            const VoiceControl c = tomControl (Model::MClub, decay);
            const auto low = summary (TomRegister::Low, c, sr);
            const auto mid = summary (TomRegister::Mid, c, sr);
            const auto high = summary (TomRegister::High, c, sr);

            // The CLUB toms sit at 84.2 / 109.2 / 139.8 Hz (MT fundamental < 120 Hz)
            // with decay scales (1.0 / 0.56 / 0.45) and tight inter-register r50 spread.
            CHECK (std::fabs (low.r50 - high.r50) < 2.0);
            CHECK (std::fabs (mid.r50 - low.r50) < 2.0);
            CHECK (mid.subShare < low.subShare && mid.subShare > high.subShare);
            CHECK (mid.highShare < 0.05);
            CHECK (std::fabs (mid.lengthMs / low.lengthMs - static_cast<double> (Tom909::decayScale (1))) < 0.03);
            CHECK (std::fabs (high.lengthMs / low.lengthMs - static_cast<double> (Tom909::decayScale (2))) < 0.03);
        }
}

TEST (mid_tom_is_finite_dc_free_and_bounded_in_every_engine)
{
    for (const double sr : kRates)
        for (int m = 0; m < kNumModels; ++m)
            for (const float tune : { -24.0f, 0.0f, 24.0f })
                for (const float extreme : { 0.0f, 1.0f })
                {
                    VoiceControl c = tomControl (static_cast<Model> (m), extreme);
                    c.tuneSt = tune;
                    c.tone01 = extreme;
                    c.punch01 = extreme;
                    c.drive01 = extreme;
                    c.humanize01 = extreme;
                    c.gearPitchDepth = 2.0f * extreme;
                    auto tom = makeTom (TomRegister::Mid, sr);
                    tom.trigger (1.0f, c);
                    // The 707 reads its ROM to the end: at -24 st the 0.79 s tom lasts four times longer.
                    const auto x = run (tom, c, sr, static_cast<Model> (m) == Model::MPcm ? 3.6 : 1.8);
                    double sum = 0.0;
                    float peak = 0.0f;
                    for (const float s : x)
                    {
                        CHECK (std::isfinite (s));
                        sum += static_cast<double> (s);
                        peak = std::max (peak, std::fabs (s));
                    }
                    CHECK (peak > 0.02f && peak < 2.5f);
                    CHECK (std::fabs (sum / static_cast<double> (x.size())) < 1.0e-3);
                    CHECK (! tom.isActive());
                }
}

TEST (slow_mid_tom_sounds_the_same_at_every_rate_and_follows_velocity)
{
    for (int m = 0; m < kNumModels; ++m)
    {
        const VoiceControl c = tomControl (static_cast<Model> (m));
        const double reference = summary (TomRegister::Mid, c, 96000.0).r50;
        for (const double sr : kRates)
        {
            CHECK (std::fabs (summary (TomRegister::Mid, c, sr).r50 - reference) < 0.5);
            const double soft = r50Db (hit (TomRegister::Mid, c, sr, 0.3f), sr);
            const double medium = r50Db (hit (TomRegister::Mid, c, sr, 0.6f), sr);
            const double full = r50Db (hit (TomRegister::Mid, c, sr, 1.0f), sr);
            CHECK (soft < medium - 1.0 && medium < full - 1.0);
        }
    }
}

TEST (mid_tom_fast_rolls_stay_near_the_first_hit)
{
    for (const double sr : kRates)
        for (int m = 0; m < kNumModels; ++m)
        {
            const VoiceControl c = tomControl (static_cast<Model> (m), 0.6f);
            auto tom = makeTom (TomRegister::Mid, sr);
            std::vector<double> levels;
            for (int i = 0; i < 16; ++i)
            {
                tom.trigger (1.0f, c);
                const auto x = run (tom, c, sr, 0.125);
                CHECK (peakIn (x, 0, x.size()) < 2.0);
                levels.push_back (r50Db (x, sr));
            }
            for (std::size_t i = 1; i < levels.size(); ++i)
                CHECK (std::fabs (levels[i] - levels[0]) < 2.0);
        }
}

TEST (tom_registers_draw_their_own_noise_and_repeat_it)
{
    constexpr double kSr = 48000.0;
    VoiceControl c = tomControl (Model::MClub);
    c.punch01 = 1.0f;
    c.tone01 = 1.0f;
    std::array<std::vector<float>, 3> x;
    for (std::size_t r = 0; r < kRegisters.size(); ++r)
    {
        x[r] = hit (kRegisters[r], c, kSr);
        CHECK (x[r] == hit (kRegisters[r], c, kSr)); // same seed, same hit

        VoiceControl tuned = c; // control: another pitch does not hide that two sticks are the same
        tuned.tuneSt = 4.0f;
        CHECK (stickLikeness (x[r], hit (kRegisters[r], tuned, kSr), kSr) > 0.9);
    }
    CHECK (std::fabs (stickLikeness (x[0], x[1], kSr)) < 0.4);
    CHECK (std::fabs (stickLikeness (x[1], x[2], kSr)) < 0.4);
    CHECK (std::fabs (stickLikeness (x[0], x[2], kSr)) < 0.4);
}

TEST (tom_register_set_before_prepare_equals_the_constructor)
{
    constexpr double kSr = 48000.0;
    CHECK (TomVoice().getRegister() == TomRegister::Low);
    for (int m = 0; m < kNumModels; ++m)
        for (const auto reg : kRegisters)
        {
            const VoiceControl c = tomControl (static_cast<Model> (m));
            TomVoice tom;
            tom.setRegister (reg);
            CHECK (tom.getRegister() == reg);
            tom.prepare (kSr, kSeed);
            tom.trigger (1.0f, c);
            CHECK (run (tom, c, kSr, 0.5) == hit (reg, c, kSr, 1.0f, 0.5));
        }
}

TEST (engine_909_tom_chromatic_pitch_is_exactly_equal_tempered)
{
    // ChromaticSt (note - root + bend) is a plain 2^(st/12) ratio; only the Tune knob uses a linear law.
    constexpr double kSr = 48000.0;
    for (const auto reg : kRegisters)
    {
        const VoiceControl base = tomControl (Model::MClub);
        const double f0 = lineHz (hit (reg, base, kSr), kSr, static_cast<double> (Tom909::baseFreqHz (static_cast<int> (reg))));
        CHECK (f0 > 50.0);

        for (const float st : { -12.0f, -7.0f, 5.0f, 12.0f })
        {
            VoiceControl chroma = base;
            chroma.chromaticSt = st;
            chroma.tuneSt = st; // what VoicePool sends: knob (0) + chromatic
            const double expected = f0 * std::pow (2.0, static_cast<double> (st) / 12.0);
            const double got = lineHz (hit (reg, chroma, kSr), kSr, expected);
            CHECK (std::fabs (got / expected - 1.0) < 0.006); // < 10 cents; the old law missed by ~6 st at +-12
        }

        // The knob keeps its law: +12 st on Tune is NOT an octave (linear span), and the knob adds on top of the note.
        VoiceControl knob = base;
        knob.tuneSt = 12.0f;
        const double knobRatio = lineHz (hit (reg, knob, kSr), kSr, f0 * 1.3) / f0;
        CHECK (knobRatio < 1.5);

        VoiceControl both = base;
        both.tuneSt = 12.0f + 7.0f;
        both.chromaticSt = 7.0f;
        const double expectedBoth = f0 * knobRatio * std::pow (2.0, 7.0 / 12.0);
        CHECK (std::fabs (lineHz (hit (reg, both, kSr), kSr, expectedBoth) / expectedBoth - 1.0) < 0.004);

        // chromaticSt == 0 is the old path bit for bit (the field is just not used).
        VoiceControl zero = knob;
        zero.chromaticSt = 0.0f;
        CHECK (hit (reg, zero, kSr) == hit (reg, knob, kSr));
    }
}

namespace
{

std::uint32_t tomRepeatSeed (TomRegister reg)
{
    return reg == TomRegister::Low ? 5u : (reg == TomRegister::Mid ? 15u : 10u);
}

VoiceControl tomControl909Repeat (float tone01)
{
    VoiceControl c;
    c.model = Model::MClub;
    c.decay01 = 0.6f;
    c.tone01 = tone01;
    c.humanize01 = 0.0f;
    return c;
}

} // namespace

TEST (slow_toms_repeat_the_same_level_hit_after_hit)
{
    for (const double sr : kRates)
        for (const auto reg : { TomRegister::Low, TomRegister::Mid, TomRegister::High })
            for (const float tone : { 0.0f, 0.5f, 1.0f })
            {
                TomVoice tom (reg);
                tom.prepare (sr, tomRepeatSeed (reg));
                const VoiceControl c = tomControl909Repeat (tone);
                double lo = 1.0e9, hi = -1.0e9;
                for (int i = 0; i < 16; ++i)
                {
                    tom.trigger (1.0f, c);
                    const auto x = run (tom, c, sr, 1.6);
                    CHECK (! tom.isActive());
                    const double level = r50Db (x, sr);
                    lo = std::min (lo, level);
                    hi = std::max (hi, level);
                }
                CHECK (hi - lo < 0.2);
            }
}

TEST (toms_roll_continues_the_ring_without_a_step)
{
    for (const double sr : kRates)
        for (const auto reg : { TomRegister::Low, TomRegister::Mid, TomRegister::High })
            for (const float tone : { 0.0f, 0.5f, 1.0f })
            {
                VoiceControl c = tomControl909Repeat (tone);
                c.gearPitchDepth = 0.0f;
                for (const int gapMs : { 125, 137, 151 })
                {
                    TomVoice with (reg), without (reg);
                    with.prepare (sr, tomRepeatSeed (reg));
                    without.prepare (sr, tomRepeatSeed (reg));
                    with.trigger (1.0f, c);
                    without.trigger (1.0f, c);
                    const auto gap = static_cast<std::size_t> (sr * gapMs * 0.001);
                    auto a = run (with, c, sr, gapMs * 0.001);
                    auto b = run (without, c, sr, gapMs * 0.001);
                    CHECK (a == b);
                    with.trigger (0.05f, c);
                    const auto a2 = run (with, c, sr, 0.020);
                    const auto b2 = run (without, c, sr, 0.020);
                    const double ring = peakIn (a, gap - static_cast<std::size_t> (sr * 0.004), static_cast<std::size_t> (sr * 0.004));
                    double worstDiff = 0.0;
                    for (std::size_t i = 0; i < a2.size(); ++i)
                        worstDiff = std::max (worstDiff, static_cast<double> (std::fabs (a2[i] - b2[i])));
                    CHECK (worstDiff < 0.28 * ring);
                }

                TomVoice tom (reg);
                tom.prepare (sr, tomRepeatSeed (reg));
                std::vector<double> levels;
                for (int i = 0; i < 16; ++i)
                {
                    tom.trigger (1.0f, c);
                    levels.push_back (r50Db (run (tom, c, sr, 0.125), sr));
                }
                for (std::size_t i = 1; i < levels.size(); ++i)
                    CHECK (std::fabs (levels[i] - levels[0]) < 1.5);
            }
}
