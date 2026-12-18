// The 606 enters as the third Model and is the first engine that reuses circuits: it plays the 808
// classes with its own data (library/engines/snap.xml) through the Model -> (circuit, data) table of
// engines/ModelCircuits.h. These tests guard that table, that the 606 sounds on the 10 families at every rate with
// values of its own, that its data never reaches the 808, and that 606.xml is parsed strictly.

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

template <typename Voice>
std::vector<float> render (Voice& voice, Model m, double sr, int n)
{
    voice.prepare (sr, 3u);
    voice.trigger (0.9f, control (m));
    const VoiceControl live = control (m);
    std::vector<float> out (static_cast<std::size_t> (n));
    for (auto& s : out)
        s = voice.process (live);
    return out;
}

/** The 606 sounds (finite, sane peak) at every rate and, on the same circuit, differs from the 808. */
template <typename Voice>
void checkFamily (Voice voice, const char* name)
{
    for (const double sr : kRates)
    {
        const int n = static_cast<int> (sr * 0.25);
        Voice a = voice;
        const auto out = render (a, Model::MSnap, sr, n);
        double peak = 0.0;
        bool finite = true;
        for (const float s : out)
        {
            finite = finite && std::isfinite (s);
            peak = std::max (peak, static_cast<double> (std::fabs (s)));
        }
        if (! finite || peak < 0.01 || peak > 1.5)
            std::printf ("%s 606 @ %.0f Hz: finite %d, peak %.4f\n", name, sr, finite ? 1 : 0, peak);
        CHECK (finite);
        CHECK (peak > 0.01 && peak < 1.5);

        Voice b = voice;
        const auto out808 = render (b, Model::MWarm, sr, n);
        if (out == out808)
            std::printf ("%s @ %.0f Hz: the 606 renders like the 808\n", name, sr);
        CHECK (out != out808);
    }
}

} // namespace

TEST (engine_606_routes_through_the_808_circuits)
{
    static_assert (routeOf (Model::MClub).circuit == Circuit::C909);
    static_assert (routeOf (Model::MWarm).circuit == Circuit::C808 && routeOf (Model::MWarm).bank == 0);
    static_assert (routeOf (Model::MSnap).circuit == Circuit::C808 && routeOf (Model::MSnap).bank == 1);
    static_assert (bank808 (Model::MClub) == -1 && bank808 (Model::MSnap) == 1);
    CHECK (kKick808Banks[1] == &kDefaultKick606Data);
    CHECK (kRide808Banks[0] == &kDefaultRide808Data);
    CHECK (std::string (modelName (Model::MSnap)) == "SNAP" && static_cast<int> (Model::MSnap) == 3);
    CHECK (isAnalogRetriggerModel (Model::MSnap));
}

TEST (engine_606_sounds_on_the_ten_families_with_its_own_values)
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

TEST (engine_606_data_never_reaches_the_808)
{
    constexpr double sr = 48000.0;
    constexpr int n = 9600;

    KickVoice plain (false);
    const auto base808 = render (plain, Model::MWarm, sr, n);
    const auto base606 = render (plain, Model::MSnap, sr, n);

    Kick808Data alt = kDefaultKick606Data;
    alt.baseFreqHzA = 80.0f;
    KickVoice changed (false);
    changed.setKick808Data (&alt, Model::MSnap);
    CHECK (render (changed, Model::MWarm, sr, n) == base808);
    CHECK (render (changed, Model::MSnap, sr, n) != base606);

    changed.setKick808Data (nullptr, Model::MSnap); // null restores the compiled 606 table, not the 808 one
    CHECK (render (changed, Model::MSnap, sr, n) == base606);
    changed.setKick808Data (&alt, Model::MClub);    // a model on another circuit is ignored
    CHECK (render (changed, Model::MWarm, sr, n) == base808);

    // Cymbals keep a crash and a ride table per bank: the ride voice follows its own.
    Cymbal808Data altRide = kDefaultRide606Data;
    altRide.bpHighQ = 3.0f;
    CymbalVoice ride (true);
    const auto ride808 = render (ride, Model::MWarm, sr, n);
    const auto ride606 = render (ride, Model::MSnap, sr, n);
    ride.setCymbal808Data (nullptr, &altRide, Model::MSnap);
    CHECK (render (ride, Model::MWarm, sr, n) == ride808);
    CHECK (render (ride, Model::MSnap, sr, n) != ride606);
}

TEST (engine_606_a_change_from_808_silences_the_808_tail)
{
    // Both engines run on the same circuit class but on separate instances: an 808 hit followed by a 606 one must
    // not leave the 808 instance ringing (the voice would stay active on a bank nobody processes).
    KickVoice kick (false);
    kick.prepare (48000.0, 0u);
    kick.trigger (1.0f, control (Model::MWarm));
    for (int i = 0; i < 480; ++i)
        (void) kick.process (control (Model::MWarm));
    kick.trigger (1.0f, control (Model::MSnap));
    VoiceControl shortDecay = control (Model::MSnap);
    shortDecay.decay01 = 0.0f;
    int samples = 0;
    while (kick.isActive() && samples < 48000 * 4)
    {
        (void) kick.process (shortDecay);
        ++samples;
    }
    CHECK (! kick.isActive());
}

TEST (engine_606_xml_is_parsed_strictly)
{
    namespace fs = std::filesystem;
    using namespace reza::audit;

    std::string xmlText;
    CHECK (detail::readWholeFile (fs::path (REZA_SOURCE_DIR) / "library" / "engines" / "snap.xml", xmlText));
    ParsedEngine parsed;
    std::string err;
    CHECK (parseEngineXml (xmlText, kEngine606Spec, parsed, err));
    CHECK (parsed.sections.size() == kEngine606Spec.sectionCount);

    // Same sections as the 808, but each file is only valid under its own id.
    CHECK (! parseEngineXml (xmlText, kEngine808Spec, parsed, err));
    CHECK (std::string (kEngine606Spec.structHeader) == "RezaEngine808Data.h");

    std::string badTom = xmlText;
    const std::string toms = "values=\"146,182.5,228\"";
    const auto pos = badTom.find (toms);
    CHECK (pos != std::string::npos);
    badTom.replace (pos, toms.size(), "values=\"146,228\"");
    CHECK (! parseEngineXml (badTom, kEngine606Spec, parsed, err));

    // The generated header carries the same values the voices report.
    CHECK (KickVoice::baseFreqHz (Model::MSnap, false) == 55.0f);
    CHECK (SnareVoice::baseFreqHz (Model::MSnap, false) == 205.0f);
    CHECK (TomVoice::baseFreqHz (Model::MSnap, TomRegister::Mid) == 182.5f);
    CHECK (PercVoice::baseFreqHz (Model::MSnap, true) == 610.0f);
    CHECK (KickVoice::baseFreqHz (Model::MWarm, false) == 47.7f); // the 808 keeps its own
}

// OH TUNE and CY TUNE used to darken the 606 (the oscillators rose, the filters stayed). tuneFilterTrack lets
// the Hat808/Cymbal808 filters follow Tune (the 808 enables it, test_engine_808.cpp); Tune 0 is untouched.
namespace
{

template <typename Voice>
std::vector<float> renderTuned (Voice voice, Model m, float tuneSt, double sr, int n)
{
    VoiceControl c = control (m);
    c.tuneSt = tuneSt;
    voice.prepare (sr, 3u);
    voice.trigger (0.9f, c);
    std::vector<float> out (static_cast<std::size_t> (n));
    for (auto& s : out)
        s = voice.process (c);
    return out;
}

template <typename Voice>
void checkTuneBrightens (const Voice& voice, const char* name)
{
    constexpr double sr = 48000.0;
    constexpr int n = 12000;
    double previous = 0.0;
    for (const float st : { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f })
    {
        const double c = centroidHz (renderTuned (voice, Model::MSnap, st, sr, n), sr);
        if (c <= previous)
            std::printf ("%s 606: centroid %.0f Hz at %+.0f st, not above %.0f Hz\n", name, c, st, previous);
        CHECK (c > previous);
        previous = c;
    }
    // Filters stay below Nyquist at the extreme of Tune and the lowest rate.
    const auto top = renderTuned (voice, Model::MSnap, 24.0f, 44100.0, 11025);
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

} // namespace

TEST (engine_606_tune_filter_track_brightens_open_hat_and_crash)
{
    CHECK (kDefaultHat606Data.tuneFilterTrack > 0.0f);
    CHECK (kDefaultCrash606Data.tuneFilterTrack > 0.0f);
    checkTuneBrightens (HatVoice (true), "open hat");
    checkTuneBrightens (CymbalVoice (false), "crash");
}

TEST (engine_606_tune_filter_track_leaves_tune_zero_and_off_untouched)
{
    constexpr double sr = 48000.0;
    constexpr int n = 9600;

    Hat808Data hatOff = kDefaultHat606Data;
    hatOff.tuneFilterTrack = 0.0f;
    HatVoice hat (true);
    HatVoice hatOffVoice (true);
    hatOffVoice.setHat808Data (&hatOff, Model::MSnap);
    // Tune 0: the tracked filters land on the same coefficients as without tracking.
    CHECK (renderTuned (hat, Model::MSnap, 0.0f, sr, n) == renderTuned (hatOffVoice, Model::MSnap, 0.0f, sr, n));
    const auto hatOn12 = renderTuned (hat, Model::MSnap, 12.0f, sr, n);
    const auto hatOff12 = renderTuned (hatOffVoice, Model::MSnap, 12.0f, sr, n);
    CHECK (hatOn12 != hatOff12);
    CHECK (centroidHz (hatOn12, sr) > centroidHz (hatOff12, sr));

    Cymbal808Data crashOff = kDefaultCrash606Data;
    crashOff.tuneFilterTrack = 0.0f;
    CymbalVoice crash (false);
    CymbalVoice crashOffVoice (false);
    crashOffVoice.setCymbal808Data (&crashOff, nullptr, Model::MSnap);
    CHECK (renderTuned (crash, Model::MSnap, 0.0f, sr, n) == renderTuned (crashOffVoice, Model::MSnap, 0.0f, sr, n));
    const auto crashOn12 = renderTuned (crash, Model::MSnap, 12.0f, sr, n);
    const auto crashOff12 = renderTuned (crashOffVoice, Model::MSnap, 12.0f, sr, n);
    CHECK (crashOn12 != crashOff12);
    CHECK (centroidHz (crashOn12, sr) > centroidHz (crashOff12, sr));

    // The 606 reads its own table: switching the 808's tracking off does not touch it.
    Hat808Data hat808Off = kDefaultHat808Data;
    hat808Off.tuneFilterTrack = 0.0f;
    HatVoice hat606 (true);
    HatVoice hat606With808Off (true);
    hat606With808Off.setHat808Data (&hat808Off, Model::MWarm);
    CHECK (renderTuned (hat606, Model::MSnap, 12.0f, sr, n) == renderTuned (hat606With808Off, Model::MSnap, 12.0f, sr, n));
}

// The 606 Crash was a 4.9-6.7 s hiss with 250 Hz-2.5 kHz buzz (output high-pass at 150-190 Hz, no tail damping,
// Decay barely moved it). The data now has a clean output high-pass, a Decay range that is audible and a tail that
// darkens as it falls (library/engines/snap.xml).
namespace
{

struct CrashMeasure
{
    double r50Db;
    double lowToHighDb; // 250 Hz-2.5 kHz against 3-20 kHz energy over the first second
    double t40Ms;       // first time the 20 ms RMS stays below -40 dB of its peak
};

CrashMeasure measureCrash606 (float decay01)
{
    constexpr double sr = 48000.0;
    VoiceControl c = control (Model::MSnap);
    c.decay01 = decay01;
    CymbalVoice voice (false);
    voice.prepare (sr, 3u);
    voice.trigger (0.9f, c);
    const auto out = run (voice, c, sr, 7.0);

    const std::size_t win = static_cast<std::size_t> (sr * 0.020);
    double peak = 0.0;
    for (std::size_t i = 0; i + win <= out.size(); i += win)
        peak = std::max (peak, rms (out, i, win));
    double t40 = -1.0;
    for (std::size_t i = 0; i + win <= out.size(); i += win)
    {
        bool stays = true;
        for (std::size_t j = i; j + win <= out.size() && stays; j += win)
            stays = toDb (rms (out, j, win) / peak) < -40.0;
        if (stays)
        {
            t40 = 1000.0 * static_cast<double> (i) / sr;
            break;
        }
    }
    const std::vector<float> first (out.begin(), out.begin() + static_cast<std::ptrdiff_t> (sr));
    return { r50Db (out, sr),
             toDb (std::sqrt (bandEnergy (first, sr, 250.0, 2500.0) / bandEnergy (first, sr, 3000.0, 20000.0))),
             t40 };
}

} // namespace

TEST (engine_606_crash_is_clean_and_decay_has_range)
{
    const auto d0 = measureCrash606 (0.0f);
    const auto d50 = measureCrash606 (0.5f);
    const auto d100 = measureCrash606 (1.0f);
    // Output high-pass out of the buzz band: the mid-low energy sits well under the metal (it was -11.5 dB).
    CHECK (d50.lowToHighDb < -15.0);
    // Decay moves the tail across a useful range and nothing rings for seconds (it was 3.3 / 3.7 / 4.6 s).
    CHECK (d0.t40Ms > 0.0 && d50.t40Ms > 0.0 && d100.t40Ms > 0.0);
    CHECK (d0.t40Ms < d50.t40Ms);
    CHECK (d50.t40Ms < d100.t40Ms);
    CHECK (d0.t40Ms < 0.4 * d100.t40Ms);
    CHECK (d100.t40Ms < 3000.0);
    // A tail that darkens as it falls: the fixed tail low-pass of before is gone.
    CHECK (kDefaultCrash606Data.tailDampFloor < 1.0f);
    CHECK (kDefaultCrash606Data.tailDampDepth > 0.0f);
}
