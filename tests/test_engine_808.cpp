// The 808 engine is back as the second Model. These tests guard what the step adds:
// every voice plays the engine of its hit until the next hit, the 808 sounds on all 10 families at every rate,
// and library/engines/warm.xml is parsed strictly.

#include "check.h"
#include "audit/LibraryValidator.h"
#include "dsp/ClapVoice.h"
#include "dsp/CongaVoice.h"
#include "dsp/CymbalVoice.h"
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

/** Hit with `hitModel`, then render `n` samples while the live control says `liveModel`. */
template <typename Voice>
std::vector<float> renderHit (Voice& voice, Model hitModel, Model liveModel, double sr, int n)
{
    voice.prepare (sr, 3u);
    voice.trigger (0.9f, control (hitModel));
    const VoiceControl live = control (liveModel);
    std::vector<float> out (static_cast<std::size_t> (n));
    for (auto& s : out)
        s = voice.process (live);
    return out;
}

template <typename Voice>
void checkHitEngineRules (Voice a, Voice b, const char* name)
{
    constexpr double sr = 48000.0;
    constexpr int n = 9600; // 200 ms
    for (int m = 0; m < kNumModels; ++m)
    {
        const auto hitModel = static_cast<Model> (m);
        const auto other = static_cast<Model> ((m + 1) % kNumModels);
        const auto steady = renderHit (a, hitModel, hitModel, sr, n);
        const auto switched = renderHit (b, hitModel, other, sr, n);
        if (steady != switched)
            std::printf ("%s: the tail of a %s hit changed with the live model\n", name, modelName (hitModel));
        CHECK (steady == switched);
    }
}

template <typename Voice>
void checkSounds (Voice voice, const char* name)
{
    for (const double sr : kRates)
    {
        const int n = static_cast<int> (sr * 0.25);
        const auto out = renderHit (voice, Model::MWarm, Model::MWarm, sr, n);
        double peak = 0.0;
        bool finite = true;
        for (const float s : out)
        {
            finite = finite && std::isfinite (s);
            peak = std::max (peak, static_cast<double> (std::fabs (s)));
        }
        if (! finite || peak < 0.01 || peak > 1.5)
            std::printf ("%s 808 @ %.0f Hz: finite %d, peak %.4f\n", name, sr, finite ? 1 : 0, peak);
        CHECK (finite);
        CHECK (peak > 0.01 && peak < 1.5);
    }
}

} // namespace

TEST (engine_808_each_voice_plays_the_engine_of_its_hit)
{
    // Kick, Snare and Clap used to pick the engine with the live `model` (left over from the engine split); now no voice does.
    checkHitEngineRules (KickVoice (false), KickVoice (false), "kick");
    checkHitEngineRules (SnareVoice (false), SnareVoice (false), "snare");
    checkHitEngineRules (ClapVoice(), ClapVoice(), "clap");
    checkHitEngineRules (HatVoice (true), HatVoice (true), "open hat");
    checkHitEngineRules (TomVoice (TomRegister::Mid), TomVoice (TomRegister::Mid), "tom");
    checkHitEngineRules (PercVoice (false), PercVoice (false), "rim");
    checkHitEngineRules (PercVoice (true), PercVoice (true), "cowbell");
    checkHitEngineRules (CymbalVoice (false), CymbalVoice (false), "crash");
    checkHitEngineRules (CongaVoice(), CongaVoice(), "conga");
    checkHitEngineRules (ShakerVoice(), ShakerVoice(), "shaker");
}

TEST (engine_808_a_model_change_silences_the_previous_engine)
{
    // A 909 kick rings; the next hit is an 808 one. The 909 tail is cut (as before the split), so once the 808 hit dies
    // the voice goes idle instead of staying active on an engine nobody processes.
    KickVoice kick (false);
    kick.prepare (48000.0, 0u);
    kick.trigger (1.0f, control (Model::MClub));
    for (int i = 0; i < 480; ++i)
        (void) kick.process (control (Model::MClub));
    kick.trigger (1.0f, control (Model::MWarm));
    VoiceControl shortDecay = control (Model::MWarm);
    shortDecay.decay01 = 0.0f;
    int samples = 0;
    while (kick.isActive() && samples < 48000 * 4)
    {
        (void) kick.process (shortDecay);
        ++samples;
    }
    CHECK (! kick.isActive());
}

TEST (engine_808_sounds_on_the_ten_families_at_every_rate)
{
    checkSounds (KickVoice (false), "kick A");
    checkSounds (KickVoice (true), "kick B");
    checkSounds (SnareVoice (false), "snare A");
    checkSounds (SnareVoice (true), "snare B");
    checkSounds (ClapVoice(), "clap");
    checkSounds (HatVoice (false), "closed hat");
    checkSounds (HatVoice (true), "open hat");
    checkSounds (TomVoice (TomRegister::Low), "low tom");
    checkSounds (TomVoice (TomRegister::High), "high tom");
    checkSounds (PercVoice (false), "rim");
    checkSounds (PercVoice (true), "cowbell");
    checkSounds (CymbalVoice (false), "crash");
    checkSounds (CymbalVoice (true), "ride");
    checkSounds (CongaVoice(), "conga");
    checkSounds (ShakerVoice(), "shaker");
}

TEST (engine_808_xml_is_parsed_strictly)
{
    namespace fs = std::filesystem;
    using namespace reza::audit;

    std::string xmlText;
    CHECK (detail::readWholeFile (fs::path (REZA_SOURCE_DIR) / "library" / "engines" / "warm.xml", xmlText));
    ParsedEngine parsed;
    std::string err;
    CHECK (parseEngineXml (xmlText, kEngine808Spec, parsed, err));
    CHECK (parsed.sections.size() == kEngine808Spec.sectionCount);

    // The 909 spec does not accept the 808 file, and the reverse.
    CHECK (! parseEngineXml (xmlText, kEngine909Spec, parsed, err));

    // A wrong array length is rejected (the 808 tom needs exactly Low, Mid and High).
    std::string badTom = xmlText;
    const auto pos = badTom.find ("values=\"93.5,134.5,183\"");
    CHECK (pos != std::string::npos);
    badTom.replace (pos, std::string ("values=\"93.5,134.5,183\"").size(), "values=\"93.5,134.5\"");
    CHECK (! parseEngineXml (badTom, kEngine808Spec, parsed, err));
    CHECK (err.find ("exactly 3") != std::string::npos);

    // A missing parameter is rejected.
    std::string missing = xmlText;
    const auto kp = missing.find ("    <PARAM name=\"bodyLevel\" value=\"0.885\"/>\n");
    CHECK (kp != std::string::npos);
    missing.erase (kp, std::string ("    <PARAM name=\"bodyLevel\" value=\"0.885\"/>\n").size());
    CHECK (! parseEngineXml (missing, kEngine808Spec, parsed, err));

    // The generated header carries the same values the engine reads.
    CHECK (KickVoice::baseFreqHz (Model::MWarm, false) == 47.7f);
    CHECK (SnareVoice::baseFreqHz (Model::MWarm, true) == 220.0f);
    CHECK (PercVoice::baseFreqHz (Model::MWarm, true) == 545.0f);
}

// Three behaviour fixes on the 808 circuit classes, each a data field that the 606 leaves off.
namespace
{

template <typename Voice>
std::vector<float> renderTuned808 (Voice voice, float tuneSt, double sr, int n)
{
    VoiceControl c = control (Model::MWarm);
    c.tuneSt = tuneSt;
    voice.prepare (sr, 3u);
    voice.trigger (0.9f, c);
    std::vector<float> out (static_cast<std::size_t> (n));
    for (auto& s : out)
        s = voice.process (c);
    return out;
}

template <typename Voice>
void checkTuneBrightens808 (const Voice& voice, const char* name)
{
    constexpr double sr = 48000.0;
    constexpr int n = 12000;
    double previous = 0.0;
    for (const float st : { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f })
    {
        const double c = centroidHz (renderTuned808 (voice, st, sr, n), sr);
        if (c <= previous)
            std::printf ("%s 808: centroid %.0f Hz at %+.0f st, not above %.0f Hz\n", name, c, st, previous);
        CHECK (c > previous);
        previous = c;
    }
    const auto top = renderTuned808 (voice, 24.0f, 44100.0, 11025);
    double peak = 0.0;
    bool finite = true;
    for (const float s : top)
    {
        finite = finite && std::isfinite (s);
        peak = std::max (peak, static_cast<double> (std::fabs (s)));
    }
    CHECK (finite);
    CHECK (peak > 0.001 && peak < 1.5);
}

/** Largest sample-to-sample jump over the peak. */
double maxDeltaOverPeak (const std::vector<float>& x)
{
    double peak = 0.0;
    double delta = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        peak = std::max (peak, static_cast<double> (std::fabs (x[i])));
        if (i > 0)
            delta = std::max (delta, static_cast<double> (std::fabs (x[i] - x[i - 1])));
    }
    return delta / std::max (peak, 1.0e-12);
}

/** Hann-windowed single-frequency magnitude over the first `n` samples, in dB. */
double toneDb (const std::vector<float>& x, double sr, double hz, std::size_t n)
{
    double re = 0.0;
    double im = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * M_PI * static_cast<double> (i) / static_cast<double> (n - 1));
        const double ph = 2.0 * M_PI * hz * static_cast<double> (i) / sr;
        re += w * x[i] * std::cos (ph);
        im -= w * x[i] * std::sin (ph);
    }
    return 10.0 * std::log10 (std::max (re * re + im * im, 1.0e-30));
}

/** Eight rim hits spaced 0.5 s (the voice is silent before each one), one buffer per hit. */
std::vector<std::vector<float>> rimTakes (PercVoice& voice, Model m, double sr)
{
    voice.prepare (sr, 3u);
    const VoiceControl c = control (m);
    std::vector<std::vector<float>> takes;
    for (int t = 0; t < 8; ++t)
    {
        voice.trigger (1.0f, c);
        std::vector<float> out (static_cast<std::size_t> (sr * 0.5));
        for (auto& s : out)
            s = voice.process (c);
        takes.push_back (std::move (out));
    }
    return takes;
}

double rmsDiffDb (const std::vector<float>& a, const std::vector<float>& b, std::size_t n)
{
    double diff = 0.0;
    double ref = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        diff += static_cast<double> (a[i] - b[i]) * (a[i] - b[i]);
        ref += static_cast<double> (a[i]) * a[i];
    }
    return 10.0 * std::log10 (std::max (diff, 1.0e-30) / std::max (ref, 1.0e-30));
}

} // namespace

TEST (engine_808_tune_filter_track_brightens_hats_and_cymbals)
{
    CHECK (kDefaultHat808Data.tuneFilterTrack > 0.0f);
    CHECK (kDefaultCrash808Data.tuneFilterTrack > 0.0f);
    CHECK (kDefaultRide808Data.tuneFilterTrack > 0.0f);
    checkTuneBrightens808 (HatVoice (false), "closed hat");
    checkTuneBrightens808 (HatVoice (true), "open hat");
    checkTuneBrightens808 (CymbalVoice (false), "crash");
    checkTuneBrightens808 (CymbalVoice (true), "ride");

    // Tune 0: the tracked filters land on the same coefficients as without tracking.
    constexpr double sr = 48000.0;
    constexpr int n = 9600;
    Hat808Data hatOff = kDefaultHat808Data;
    hatOff.tuneFilterTrack = 0.0f;
    for (const bool open : { false, true })
    {
        HatVoice hat (open);
        HatVoice hatOffVoice (open);
        hatOffVoice.setHat808Data (&hatOff, Model::MWarm);
        CHECK (renderTuned808 (hat, 0.0f, sr, n) == renderTuned808 (hatOffVoice, 0.0f, sr, n));
        CHECK (renderTuned808 (hat, 12.0f, sr, n) != renderTuned808 (hatOffVoice, 12.0f, sr, n));
    }
    Cymbal808Data crashOff = kDefaultCrash808Data;
    Cymbal808Data rideOff = kDefaultRide808Data;
    crashOff.tuneFilterTrack = 0.0f;
    rideOff.tuneFilterTrack = 0.0f;
    for (const bool ride : { false, true })
    {
        CymbalVoice cym (ride);
        CymbalVoice cymOff (ride);
        cymOff.setCymbal808Data (&crashOff, &rideOff, Model::MWarm);
        CHECK (renderTuned808 (cym, 0.0f, sr, n) == renderTuned808 (cymOff, 0.0f, sr, n));
        CHECK (renderTuned808 (cym, 12.0f, sr, n) != renderTuned808 (cymOff, 12.0f, sr, n));
    }
}

TEST (engine_808_snare_wire_clip_softens_the_snappy_crest)
{
    CHECK (kDefaultSnare808Data.wireClip > 0.0f);
    CHECK (kDefaultSnare606Data.wireClip == 0.0f);

    Snare808Data off = kDefaultSnare808Data;
    off.wireClip = 0.0f;
    for (const bool secondary : { false, true })
    {
        for (const double sr : kRates)
        {
            const int n = static_cast<int> (sr * 0.3);
            SnareVoice on (secondary);
            SnareVoice raw (secondary);
            raw.setSnare808Data (&off, Model::MWarm);
            const double onRatio = maxDeltaOverPeak (renderTuned808 (on, 0.0f, sr, n));
            const double rawRatio = maxDeltaOverPeak (renderTuned808 (raw, 0.0f, sr, n));
            if (onRatio > 0.80 || onRatio > 0.75 * rawRatio)
                std::printf ("snare %c 808 @ %.0f Hz: MaxDelta/peak %.3f (unclipped %.3f)\n",
                             secondary ? 'B' : 'A', sr, onRatio, rawRatio);
            CHECK (onRatio <= 0.80);
            CHECK (onRatio < 0.75 * rawRatio);
        }
    }
}

TEST (engine_808_rim_hits_from_rest_repeat_on_the_body_peak)
{
    CHECK (kDefaultRim808Data.restPhaseReset > 0.0f);
    CHECK (kDefaultRim606Data.restPhaseReset == 0.0f);

    constexpr double sr = 48000.0;
    const auto win = static_cast<std::size_t> (sr * 0.040);
    PercVoice rim;
    const auto takes = rimTakes (rim, Model::MWarm, sr);
    for (std::size_t t = 0; t < takes.size(); ++t)
    {
        // Same hit every time (only the stick noise differs) and the body on 457 Hz, not the 417 Hz side peak.
        const double diff = rmsDiffDb (takes[0], takes[t], win);
        const double body = toneDb (takes[t], sr, 457.0, win);
        const double side = toneDb (takes[t], sr, 417.0, win);
        if (diff > -20.0 || body < side + 3.0)
            std::printf ("rim 808 take %zu: diff %.1f dB, 457 Hz %.1f dB, 417 Hz %.1f dB\n", t + 1, diff, body, side);
        CHECK (diff <= -20.0); // the stick noise alone keeps it near -27 dB
        CHECK (body >= side + 3.0);
    }

    // The 606 keeps its free-running oscillators: its hits still differ from one another.
    PercVoice rim606;
    const auto takes606 = rimTakes (rim606, Model::MSnap, sr);
    CHECK (rmsDiffDb (takes606[0], takes606[1], win) > -10.0);
}
