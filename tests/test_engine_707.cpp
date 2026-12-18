// The 707 enters as the fourth Model, a PCM engine with its own circuit: one 8-bit ROM per
// voice played by RomPlayer (engines/707/). These tests guard the route, that the 707 sounds on the 16 slots at
// every rate and differs from the other engines, that a retrigger never clicks, that its data reaches only its voice,
// that a change of engine silences the 707 tail, and that 707.xml is parsed strictly. They hold with
// REZA_ROMS_DIR set (WAV tables) and OFF (DSP tables).

#include "check.h"
#include "audit/LibraryValidator.h"
#include "dsp/ClapVoice.h"
#include "dsp/CongaVoice.h"
#include "dsp/CymbalVoice.h"
#include "dsp/GearVisibility.h"
#include "dsp/HatVoice.h"
#include "dsp/KickVoice.h"
#include "dsp/PercVoice.h"
#include "dsp/ShakerVoice.h"
#include "dsp/SnareVoice.h"
#include "dsp/TomVoice.h"
#include "voice_test_tools.h"

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace reza;
using namespace reza::dsp;
using namespace reza::test;

namespace
{

VoiceControl control (Model m)
{
    VoiceControl c;
    c.model = m;
    c.humanize01 = 0.0f;
    return c;
}

template <typename Voice>
std::vector<float> render (Voice& voice, Model m, double sr, int n, const VoiceControl* live = nullptr)
{
    const VoiceControl ctrl = live != nullptr ? *live : control (m);
    voice.prepare (sr, 3u);
    voice.trigger (0.9f, ctrl);
    std::vector<float> out (static_cast<std::size_t> (n));
    for (auto& s : out)
        s = voice.process (ctrl);
    return out;
}

/** The 707 sounds (finite, sane peak) at every rate and differs from the 909 and the 808. */
template <typename Voice>
void checkFamily (Voice voice, const char* name)
{
    for (const double sr : kRates)
    {
        const int n = static_cast<int> (sr * 0.25);
        Voice a = voice;
        const auto out = render (a, Model::MPcm, sr, n);
        double peak = 0.0;
        bool finite = true;
        for (const float s : out)
        {
            finite = finite && std::isfinite (s);
            peak = std::max (peak, static_cast<double> (std::fabs (s)));
        }
        if (! finite || peak < 0.01 || peak > 1.5)
            std::printf ("%s 707 @ %.0f Hz: finite %d, peak %.4f\n", name, sr, finite ? 1 : 0, peak);
        CHECK (finite);
        CHECK (peak > 0.01 && peak < 1.5);

        for (const Model other : { Model::MClub, Model::MWarm })
        {
            Voice b = voice;
            if (out == render (b, other, sr, n))
                std::printf ("%s @ %.0f Hz: the 707 renders like the %s\n", name, sr, modelName (other));
            CHECK (out != render (b, other, sr, n));
        }
    }
}

double maxStep (const std::vector<float>& x, std::size_t from, std::size_t to)
{
    double m = 0.0;
    for (std::size_t i = from + 1; i < to && i < x.size(); ++i)
        m = std::max (m, static_cast<double> (std::fabs (x[i] - x[i - 1])));
    return m;
}

} // namespace

TEST (engine_707_routes_to_its_own_circuit)
{
    static_assert (static_cast<int> (Model::MPcm) == 2 && kNumModels == 5);
    static_assert (routeOf (Model::MPcm).circuit == Circuit::C707);
    static_assert (bank808 (Model::MPcm) == -1);
    CHECK (std::string (modelName (Model::MPcm)) == "PCM");
    CHECK (std::string (modelDisplayLabel (Model::MPcm)) == "PCM \xc2\xb7 8-bit PCM");
    CHECK (! isAnalogRetriggerModel (Model::MPcm));
    CHECK (kRom707KickA.bitDepth == 8u && kRom707Shaker.bitDepth == 8u);
    // The pitch envelope knobs act on no 707 voice; ROM Bits is gone, COLOR Bits replaces it.
    for (int v = 0; v < kNumVoices; ++v)
        CHECK (! gearKnobActs (Model::MPcm, v, VoiceParam::GearPitchDepth));
}

TEST (engine_707_sounds_on_the_sixteen_slots)
{
    checkFamily (KickVoice (false), "kick A");
    checkFamily (KickVoice (true), "kick B");
    checkFamily (SnareVoice (false), "snare A");
    checkFamily (SnareVoice (true), "snare B");
    checkFamily (ClapVoice(), "clap");
    checkFamily (HatVoice (false), "closed hat");
    checkFamily (HatVoice (true), "open hat");
    checkFamily (TomVoice (TomRegister::Low), "low tom");
    checkFamily (TomVoice (TomRegister::Mid), "mid tom");
    checkFamily (TomVoice (TomRegister::High), "high tom");
    checkFamily (PercVoice (false), "rim");
    checkFamily (PercVoice (true), "cowbell");
    checkFamily (CymbalVoice (false), "crash");
    checkFamily (CymbalVoice (true), "ride");
    checkFamily (CongaVoice(), "conga");
    checkFamily (ShakerVoice(), "shaker");
}

TEST (engine_707_variants_play_their_own_rom)
{
    constexpr double sr = 48000.0;
    constexpr int n = 4800;
    KickVoice a (false), b (true);
    CHECK (render (a, Model::MPcm, sr, n) != render (b, Model::MPcm, sr, n));
    TomVoice lo (TomRegister::Low), hi (TomRegister::High);
    CongaVoice conga;
    const auto hiOut = render (hi, Model::MPcm, sr, n);
    CHECK (render (lo, Model::MPcm, sr, n) != hiOut);
    CHECK (render (conga, Model::MPcm, sr, n) != hiOut); // the High Tom ROM, faster and shorter
    CHECK (KickVoice::baseFreqHz (Model::MPcm, false) == kDefault707KickAData.baseFreqHz);
    CHECK (TomVoice::baseFreqHz (Model::MPcm, TomRegister::Mid) == kDefault707MidTomData.baseFreqHz);
    CHECK (CongaVoice::baseFreqHz (Model::MPcm) == kDefault707CongaData.baseFreqHz);
}

TEST (engine_707_controls_act_and_neutral_tone_is_the_rom)
{
    constexpr double sr = 48000.0;
    constexpr int n = 9600;
    VoiceControl base = control (Model::MPcm);
    SnareVoice voice (false);
    const auto neutral = render (voice, Model::MPcm, sr, n, &base);

    auto energyAfter = [] (const std::vector<float>& x, std::size_t from)
    {
        double e = 0.0;
        for (std::size_t i = from; i < x.size(); ++i)
            e += static_cast<double> (x[i]) * x[i];
        return e;
    };
    VoiceControl shortDecay = base;
    shortDecay.decay01 = 0.0f;
    CHECK (energyAfter (render (voice, Model::MPcm, sr, n, &shortDecay), 2400) < 0.1 * energyAfter (neutral, 2400));

    VoiceControl dark = base;
    dark.tone01 = 0.0f;
    CHECK (render (voice, Model::MPcm, sr, n, &dark) != neutral);
    VoiceControl tuned = base;
    tuned.tuneSt = 7.0f;
    CHECK (render (voice, Model::MPcm, sr, n, &tuned) != neutral);
    VoiceControl punchy = base;
    punchy.punch01 = 1.0f;
    CHECK (render (voice, Model::MPcm, sr, n, &punchy) != neutral);
}

TEST (engine_707_retrigger_does_not_click)
{
    // A new hit on a ringing voice hands the old one to a 2 ms fade: no step larger than the ROM's own.
    constexpr double sr = 48000.0;
    TomVoice tom (TomRegister::Low);
    const VoiceControl c = control (Model::MPcm);
    tom.prepare (sr, 0u);
    tom.trigger (1.0f, c);
    std::vector<float> out;
    for (int i = 0; i < 4000; ++i)
        out.push_back (tom.process (c));
    const double ownStep = maxStep (out, 0, out.size());
    tom.trigger (1.0f, c);
    for (int i = 0; i < 4000; ++i)
        out.push_back (tom.process (c));
    CHECK (maxStep (out, 3990, 4010) <= ownStep * 1.05 + 1.0e-6);
}

TEST (engine_707_data_reaches_only_its_voice)
{
    constexpr double sr = 48000.0;
    constexpr int n = 9600;
    KickVoice a (false), b (true);
    const auto baseA = render (a, Model::MPcm, sr, n);
    const auto baseB = render (b, Model::MPcm, sr, n);
    const auto base808 = render (a, Model::MWarm, sr, n);

    Rom707Data alt = kDefault707KickAData;
    alt.level = 0.4f;
    a.setKick707Data (&alt);
    CHECK (render (a, Model::MPcm, sr, n) != baseA);
    CHECK (render (a, Model::MWarm, sr, n) == base808);
    CHECK (render (b, Model::MPcm, sr, n) == baseB); // Kick B keeps its own table
    a.setKick707Data (nullptr);
    CHECK (render (a, Model::MPcm, sr, n) == baseA);

    CongaVoice conga;
    const auto baseConga = render (conga, Model::MPcm, sr, n);
    Conga707Data altConga = kDefault707CongaData;
    altConga.pitchRatio = 1.2f;
    conga.setConga707Data (&altConga);
    CHECK (render (conga, Model::MPcm, sr, n) != baseConga);
}

TEST (engine_707_a_change_of_engine_silences_the_707_tail)
{
    CymbalVoice crash (false);
    crash.prepare (48000.0, 0u);
    crash.trigger (1.0f, control (Model::MPcm));
    for (int i = 0; i < 480; ++i)
        (void) crash.process (control (Model::MPcm));
    crash.trigger (1.0f, control (Model::MWarm));
    VoiceControl shortDecay = control (Model::MWarm);
    shortDecay.decay01 = 0.0f;
    int samples = 0;
    while (crash.isActive() && samples < 48000 * 6)
    {
        (void) crash.process (shortDecay);
        ++samples;
    }
    CHECK (! crash.isActive());
}

TEST (engine_707_xml_is_parsed_strictly)
{
    namespace fs = std::filesystem;
    using namespace reza::audit;

    std::string xmlText;
    CHECK (reza::audit::detail::readWholeFile (fs::path (REZA_SOURCE_DIR) / "library" / "engines" / "pcm.xml", xmlText));
    ParsedEngine parsed;
    std::string err;
    CHECK (parseEngineXml (xmlText, kEngine707Spec, parsed, err));
    CHECK (parsed.sections.size() == kEngine707Spec.sectionCount);
    CHECK (kEngine707Spec.sectionCount == 16 && kNumRomTables707 == 15);
    CHECK (! parseEngineXml (xmlText, kEngine808Spec, parsed, err));

    // The Conga has no table recipe: a synth field there is an error.
    std::string badConga = xmlText;
    const auto pos = badConga.find ("<CONGA>");
    CHECK (pos != std::string::npos);
    badConga.insert (pos + 7, "<PARAM name=\"synthSeed\" value=\"1\"/>");
    CHECK (! parseEngineXml (badConga, kEngine707Spec, parsed, err));
}

namespace
{

/** Energy in dB of x[from..] after a 2-pole filter (high-pass when `high`). */
double bandDb (const std::vector<float>& x, double sr, float hz, bool high, std::size_t from)
{
    SvfFilter f;
    f.prepare (sr);
    f.setParams (hz, 0.707f);
    double e = 1.0e-20;
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        const auto o = f.process (x[i]);
        const double y = high ? o.hp : o.lp;
        if (i >= from)
            e += y * y;
    }
    return 10.0 * std::log10 (e);
}

/** The audit's cliff (tools/audit/KitMetrics.h): largest drop between adjacent 4 ms peaks while above -60 dBFS;
    with fromSec > 0, only the drops into a window that starts after fromSec. */
double cliffDb (const std::vector<float>& x, double sr, double fromSec = 0.0)
{
    const auto step = static_cast<std::size_t> (std::lround (sr * 0.002));
    std::vector<double> w;
    for (std::size_t i = 0; i + step <= x.size(); i += step)
    {
        double m = 0.0;
        for (std::size_t j = i; j < i + step; ++j)
            m = std::max (m, static_cast<double> (std::fabs (x[j])));
        w.push_back (m);
    }
    auto db = [] (double v) { return 20.0 * std::log10 (std::max (v, 1.0e-12)); };
    double worst = 0.0;
    for (std::size_t i = 1; i + 2 < w.size(); ++i)
    {
        const double before = std::max (w[i - 1], w[i]);
        const double after = std::max (w[i + 1], w[i + 2]);
        const double afterSec = static_cast<double> ((i + 1) * step) / sr;
        if (before > 1.0e-3 && afterSec >= fromSec)
            worst = std::max (worst, db (before) - db (after));
    }
    return worst;
}

/** Whole hit at the kit's controls (Decay 50, Tune 0); at the extremes of Decay and Tune, the end of the table only
    (from 4 ms before it): the ROMs' own content may drop to zero earlier (the Kick A data has a 2 ms gap of zeros
    at 108 ms), which is not the end-of-table step this guards. */
template <typename Voice>
void checkNoCliff (Voice voice, const char* name, const RomTable& rom, float pitchRatio)
{
    for (const double sr : { 44100.0, 48000.0 })
        for (const float decay : { 0.5f, 1.0f })
            for (const float tune : { 0.0f, -12.0f, 12.0f })
            {
                VoiceControl c = control (Model::MPcm);
                c.decay01 = decay;
                c.tuneSt = tune;
                Voice v = voice;
                const double endSec = static_cast<double> (rom.length) / rom.sampleRate
                                    / (static_cast<double> (pitchRatio) * std::exp2 (tune / 12.0));
                // The whole table plus a margin (the longest ROM, the Ride, lasts 5.5 s at -12 st).
                const auto out = render (v, Model::MPcm, sr, static_cast<int> (sr * std::max (2.8, endSec + 0.3)), &c);
                const bool kitControls = decay == 0.5f && tune == 0.0f;
                const double cliff = cliffDb (out, sr, kitControls ? 0.0 : endSec - 0.004);
                if (cliff >= 40.0)
                    std::printf ("%s 707 @ %.0f Hz, decay %.1f, tune %+.0f: cliff %.1f dB\n", name, sr, decay, tune, cliff);
                CHECK (cliff < 40.0);
                CHECK (! v.isActive()); // the silent tail ends
            }
}

} // namespace

TEST (engine_707_rom_end_has_no_cliff)
{
    // The last 20 ms of every ROM fade 80 dB (linear in dB; longer when tuned down) and the hit keeps 40 ms of
    // silence for the voice's DC blocker, so no voice ends on a step (the audit's cliff, < 40 dB in 4 ms).
    checkNoCliff (KickVoice (false), "kick A", kRom707KickA, kDefault707KickAData.pitchRatio);
    checkNoCliff (KickVoice (true), "kick B", kRom707KickB, kDefault707KickBData.pitchRatio);
    checkNoCliff (SnareVoice (false), "snare A", kRom707SnareA, kDefault707SnareAData.pitchRatio);
    checkNoCliff (SnareVoice (true), "snare B", kRom707SnareB, kDefault707SnareBData.pitchRatio);
    checkNoCliff (ClapVoice(), "clap", kRom707Clap, kDefault707ClapData.pitchRatio);
    checkNoCliff (HatVoice (false), "closed hat", kRom707Ch, kDefault707ChData.pitchRatio);
    checkNoCliff (HatVoice (true), "open hat", kRom707Oh, kDefault707OhData.pitchRatio);
    checkNoCliff (TomVoice (TomRegister::Low), "low tom", kRom707LowTom, kDefault707LowTomData.pitchRatio);
    checkNoCliff (TomVoice (TomRegister::Mid), "mid tom", kRom707MidTom, kDefault707MidTomData.pitchRatio);
    checkNoCliff (TomVoice (TomRegister::High), "high tom", kRom707HighTom, kDefault707HighTomData.pitchRatio);
    checkNoCliff (PercVoice (false), "rim", kRom707Rim, kDefault707RimData.pitchRatio);
    checkNoCliff (PercVoice (true), "cowbell", kRom707Cowbell, kDefault707CowbellData.pitchRatio);
    checkNoCliff (CymbalVoice (false), "crash", kRom707Crash, kDefault707CrashData.pitchRatio);
    checkNoCliff (CymbalVoice (true), "ride", kRom707Ride, kDefault707RideData.pitchRatio);
    checkNoCliff (CongaVoice(), "conga", kRom707HighTom, kDefault707CongaData.pitchRatio);
    checkNoCliff (ShakerVoice(), "shaker", kRom707Shaker, kDefault707ShakerData.pitchRatio);
}

TEST (engine_707_snare_snappy_moves_the_wire_band)
{
    // On Snare A/B, Punch sets the gain of the band above a complementary 1.8 kHz crossover. At Punch 50 the
    // output is the ROM as before (identical to the crossover switched off); the band falls toward Punch 0 and rises
    // toward 100, monotonic, while the body below 400 Hz stays put.
    constexpr double sr = 48000.0;
    constexpr int n = 9600;
    const auto from = static_cast<std::size_t> (sr * 0.015); // past Punch's own 12 ms transient
    for (const bool snareB : { false, true })
    {
        const Rom707Data& compiled = snareB ? kDefault707SnareBData : kDefault707SnareAData;
        CHECK (compiled.snappyHz > 0.0f);
        SnareVoice voice (snareB);
        VoiceControl c = control (Model::MPcm);
        const auto neutral = render (voice, Model::MPcm, sr, n, &c);

        Rom707Data off = compiled;
        off.snappyHz = 0.0f;
        voice.setSnare707Data (&off);
        CHECK (render (voice, Model::MPcm, sr, n, &c) == neutral);
        voice.setSnare707Data (nullptr);

        double lastHigh = -1.0e9;
        double highAt[5] {};
        double lowAt[5] {};
        for (int k = 0; k < 5; ++k)
        {
            c.punch01 = 0.25f * static_cast<float> (k);
            const auto out = render (voice, Model::MPcm, sr, n, &c);
            highAt[k] = bandDb (out, sr, 4000.0f, true, from);
            lowAt[k] = bandDb (out, sr, 400.0f, false, from);
            CHECK (highAt[k] > lastHigh + 1.0);
            lastHigh = highAt[k];
        }
        if (highAt[2] - highAt[0] < 18.0 || highAt[4] - highAt[2] < 3.0)
            std::printf ("snare %c: wire band %.1f / %.1f / %.1f dB\n", snareB ? 'B' : 'A', highAt[0], highAt[2], highAt[4]);
        CHECK (highAt[2] - highAt[0] >= 18.0);                             // Punch 0 removes the wires
        CHECK (highAt[4] - highAt[2] >= 3.0 && highAt[4] - highAt[2] <= 6.0); // Punch 100 lifts them gently
        for (int k = 0; k < 5; ++k)
            CHECK (std::fabs (lowAt[k] - lowAt[2]) < 1.0);
    }
}

TEST (engine_707_kick_keeps_the_rom_plateau_and_ends_with_it)
{
    // The 707 kick has no DC blocker (the ROM ends in zeros, the saturation is symmetric) and Decay 50 keeps
    // the ROM's 0-60 ms plateau, so the body is the ROM's and nothing rings after the table ends.
    constexpr double sr = 48000.0;
    for (const bool kickB : { false, true })
    {
        KickVoice voice (kickB);
        const auto out = render (voice, Model::MPcm, sr, static_cast<int> (sr * 0.3));
        auto peak = [&] (double t0, double t1)
        {
            double m = 0.0;
            for (auto i = static_cast<std::size_t> (t0 * sr); i < static_cast<std::size_t> (t1 * sr); ++i)
                m = std::max (m, static_cast<double> (std::fabs (out[i])));
            return 20.0 * std::log10 (std::max (m, 1.0e-12));
        };
        const double early = peak (0.005, 0.025);
        const double late = peak (0.040, 0.060);
        if (std::fabs (late - early) > 1.5)
            std::printf ("kick %c: plateau %.2f -> %.2f dB\n", kickB ? 'B' : 'A', early, late);
        CHECK (std::fabs (late - early) <= 1.5);

        const auto& rom = kickB ? kRom707KickB : kRom707KickA;
        const double romSamples = static_cast<double> (rom.length) * sr / rom.sampleRate;
        const auto end = static_cast<std::size_t> (std::ceil (romSamples)) + 2;
        double after = 0.0;
        for (std::size_t i = end; i < out.size(); ++i)
            after = std::max (after, static_cast<double> (std::fabs (out[i])));
        CHECK (after == 0.0);
    }
}
