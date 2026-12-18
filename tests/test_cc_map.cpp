// CC -> parameter map core: assignment rules, knob curves, Trado Link preset.
// The "resolve allocates nothing" test lives in test_noalloc.cpp, which owns the operator new hook.

#include "check.h"
#include "dsp/CcMap.h"

#include <cmath>

using namespace reza;
using namespace reza::dsp;

namespace
{
constexpr int kDecay  = static_cast<int> (VoiceParam::Decay);
constexpr int kTone   = static_cast<int> (VoiceParam::Tone);
constexpr int kFilter = static_cast<int> (VoiceParam::Filter);
constexpr int kCutoff = static_cast<int> (VoiceParam::SculptCutoff);

bool near (float a, float b, float tol) { return std::fabs (a - b) <= tol; }
} // namespace

TEST (cc_map_starts_empty_and_resolves_nothing)
{
    CcMap map;
    CHECK (map.count() == 0);
    CHECK (! map.resolve (74, 100, 0).valid);
    CcEntry e;
    CHECK (! map.entryAt (0, e));
    CHECK (! map.find (74, e));
}

TEST (cc_map_assign_and_resolve_voice_and_master)
{
    CcMap map;
    CHECK (map.assign (74, CcKind::Voice, kFilter) == CcAssignResult::Ok);
    CHECK (map.assign (20, CcKind::Master, static_cast<int> (MasterParam::Drive)) == CcAssignResult::Ok);
    CHECK (map.count() == 2);

    const CcResolved v = map.resolve (74, 127, 5);
    CHECK (v.valid);
    CHECK (v.bankIndex == voiceParamIndex (5, VoiceParam::Filter)); // follows the selected voice
    CHECK (near (v.value, 100.0f, 1e-3f));

    const CcResolved m = map.resolve (20, 127, 5);
    CHECK (m.valid);
    CHECK (m.bankIndex == masterParamIndex (MasterParam::Drive)); // ignores the selected voice
    CHECK (near (m.value, 100.0f, 1e-3f));

    CHECK (map.resolve (74, 0, 15).bankIndex == voiceParamIndex (15, VoiceParam::Filter));
    CHECK (! map.resolve (74, 64, -1).valid);
    CHECK (! map.resolve (74, 64, kNumVoices).valid);
    CHECK (! map.resolve (75, 64, 0).valid);

    CcEntry e;
    CHECK (map.find (74, e) && e.kind == CcKind::Voice && e.param == kFilter);
    CHECK (map.find (20, e) && e.kind == CcKind::Master && e.param == static_cast<int> (MasterParam::Drive));
    CHECK (map.ccForParam (CcKind::Voice, kFilter) == 74);
    CHECK (map.ccForParam (CcKind::Voice, kDecay) == -1);
}

TEST (cc_map_one_cc_one_destination_and_back)
{
    CcMap map;
    CHECK (map.assign (1, CcKind::Voice, kDecay) == CcAssignResult::Ok);

    // Same CC to a new destination: the old destination loses its link.
    CHECK (map.assign (1, CcKind::Voice, kTone) == CcAssignResult::Ok);
    CHECK (map.count() == 1);
    CHECK (map.ccForParam (CcKind::Voice, kDecay) == -1);
    CHECK (map.ccForParam (CcKind::Voice, kTone) == 1);

    // Same destination from a new CC: the old CC loses its link.
    CHECK (map.assign (11, CcKind::Voice, kTone) == CcAssignResult::Ok);
    CHECK (map.count() == 1);
    CcEntry e;
    CHECK (! map.find (1, e));
    CHECK (map.find (11, e) && e.param == kTone);
    CHECK (! map.resolve (1, 64, 0).valid);

    // CC A on dest X, CC B on dest Y; assigning A to Y leaves a single entry.
    CcMap two;
    two.assign (1, CcKind::Voice, kDecay);
    two.assign (2, CcKind::Voice, kTone);
    CHECK (two.assign (1, CcKind::Voice, kTone) == CcAssignResult::Ok);
    CHECK (two.count() == 1);
    CHECK (two.ccForParam (CcKind::Voice, kTone) == 1);
    CHECK (! two.find (2, e));

    // A voice param and a master param with the same index are different destinations.
    CcMap kinds;
    CHECK (kinds.assign (3, CcKind::Voice, 0) == CcAssignResult::Ok);
    CHECK (kinds.assign (4, CcKind::Master, 0) == CcAssignResult::Ok);
    CHECK (kinds.count() == 2);
}

TEST (cc_map_rejects_reserved_and_out_of_range_cc)
{
    CcMap map;
    for (int cc : { 120, 121, 123, -1, 128, 1000 })
        CHECK (map.assign (cc, CcKind::Voice, kDecay) == CcAssignResult::BadCc);
    CHECK (map.count() == 0);

    CHECK (map.assign (0, CcKind::Voice, kDecay) == CcAssignResult::Ok);
    CHECK (map.assign (127, CcKind::Voice, kTone) == CcAssignResult::Ok);
    CHECK (map.assign (119, CcKind::Voice, kFilter) == CcAssignResult::Ok);
    CHECK (map.assign (122, CcKind::Voice, static_cast<int> (VoiceParam::Drive)) == CcAssignResult::Ok);
    CHECK (map.resolve (0, 127, 0).valid);
    CHECK (map.resolve (127, 127, 0).valid);
}

TEST (cc_map_rejects_non_float_and_out_of_range_params)
{
    CcMap map;
    for (VoiceParam p : { VoiceParam::Mute, VoiceParam::Solo, VoiceParam::SampleReverse, VoiceParam::SamplePhaseInvert,
                          VoiceParam::SampleChromatic, VoiceParam::CompMode, VoiceParam::SculptColorMode,
                          VoiceParam::SculptFilterMode, VoiceParam::Model })
        CHECK (map.assign (10, CcKind::Voice, static_cast<int> (p)) == CcAssignResult::BadParam);

    CHECK (map.assign (10, CcKind::Master, static_cast<int> (MasterParam::DriveMode)) == CcAssignResult::BadParam);
    CHECK (map.assign (10, CcKind::Master, static_cast<int> (MasterParam::SoftClip)) == CcAssignResult::BadParam);
    CHECK (map.assign (10, CcKind::Master, static_cast<int> (MasterParam::MacroTuneScope)) == CcAssignResult::BadParam);
    CHECK (map.assign (10, CcKind::Voice, -1) == CcAssignResult::BadParam);
    CHECK (map.assign (10, CcKind::Voice, kParamsPerVoice) == CcAssignResult::BadParam);
    CHECK (map.assign (10, CcKind::Master, kMasterParams) == CcAssignResult::BadParam);
    CHECK (map.count() == 0);
}

TEST (cc_map_every_float_param_can_be_assigned)
{
    for (int p = 0; p < kParamsPerVoice; ++p)
        CHECK (CcMap::isAssignableParam (CcKind::Voice, p) == (kVoiceParamDescs[static_cast<std::size_t> (p)].kind == ParamKind::Float));
    for (int p = 0; p < kMasterParams; ++p)
        CHECK (CcMap::isAssignableParam (CcKind::Master, p) == (kMasterParamDescs[static_cast<std::size_t> (p)].kind == ParamKind::Float));
}

TEST (cc_map_capacity_is_32_and_full_leaves_map_intact)
{
    CcMap map;
    int cc = 0;
    int filled = 0;
    // Fill with distinct CC/destination pairs: Float voice params first, then Float master params.
    for (int p = 0; p < kParamsPerVoice && filled < kMaxCcMappings; ++p)
    {
        if (! CcMap::isAssignableParam (CcKind::Voice, p))
            continue;
        while (! CcMap::isAssignableCc (cc))
            ++cc;
        CHECK (map.assign (cc++, CcKind::Voice, p) == CcAssignResult::Ok);
        ++filled;
    }
    CHECK (filled == kMaxCcMappings);
    CHECK (map.count() == kMaxCcMappings);

    // A new CC to a new destination does not fit and changes nothing.
    const int freeCc = 127;
    CcEntry before;
    CHECK (! map.find (freeCc, before));
    CHECK (map.assign (freeCc, CcKind::Master, static_cast<int> (MasterParam::Glue)) == CcAssignResult::Full);
    CHECK (map.count() == kMaxCcMappings);
    CHECK (map.ccForParam (CcKind::Master, static_cast<int> (MasterParam::Glue)) == -1);

    // Replacing an existing link still works when full.
    CHECK (map.assign (0, CcKind::Master, static_cast<int> (MasterParam::Glue)) == CcAssignResult::Ok);
    CHECK (map.count() == kMaxCcMappings); // CC 0 keeps its slot and drops its old destination
    CHECK (map.ccForParam (CcKind::Master, static_cast<int> (MasterParam::Glue)) == 0);
    CHECK (map.ccForParam (CcKind::Voice, static_cast<int> (VoiceParam::Tune)) == -1);
}

TEST (cc_map_remove_and_clear)
{
    CcMap map;
    map.assign (1, CcKind::Voice, kDecay);
    map.assign (11, CcKind::Voice, kTone);
    map.assign (74, CcKind::Master, static_cast<int> (MasterParam::Glue));

    CHECK (map.removeCc (1));
    CHECK (! map.removeCc (1));
    CHECK (map.count() == 2);
    CHECK (map.removeParam (CcKind::Voice, kTone));
    CHECK (! map.removeParam (CcKind::Voice, kTone));
    CHECK (map.count() == 1);
    CHECK (! map.removeParam (CcKind::Voice, static_cast<int> (VoiceParam::Pan)));
    map.clear();
    CHECK (map.count() == 0);
    CHECK (! map.resolve (74, 64, 0).valid);
}

TEST (cc_map_curve_extremes_and_linear_midpoint)
{
    CcMap map;
    map.assign (1, CcKind::Voice, kDecay);   // 0..100 %
    map.assign (2, CcKind::Voice, kFilter);  // -100..100 % bipolar
    map.assign (3, CcKind::Voice, static_cast<int> (VoiceParam::Volume)); // -60..6 dB
    map.assign (4, CcKind::Voice, static_cast<int> (VoiceParam::Tune));   // -12..12 st

    CHECK (near (map.resolve (1, 0, 0).value, 0.0f, 1e-4f));
    CHECK (near (map.resolve (1, 127, 0).value, 100.0f, 1e-3f));
    CHECK (near (map.resolve (2, 0, 0).value, -100.0f, 1e-3f));
    CHECK (near (map.resolve (2, 127, 0).value, 100.0f, 1e-3f));
    CHECK (near (map.resolve (3, 0, 0).value, -60.0f, 1e-3f));
    CHECK (near (map.resolve (3, 127, 0).value, 6.0f, 1e-3f));
    CHECK (near (map.resolve (4, 0, 0).value, -12.0f, 1e-3f));
    CHECK (near (map.resolve (4, 127, 0).value, 12.0f, 1e-3f));

    // CC 64 on a bipolar knob is the centre to within one CC step (200 / 127 = 1.57 %).
    const float f64 = map.resolve (2, 64, 0).value;
    CHECK (std::fabs (f64) < 1.0f);
    CHECK (near (map.resolve (4, 64, 0).value, 0.0f, 0.1f));

    // Out-of-range values clamp to the 7-bit range.
    CHECK (near (map.resolve (1, 500, 0).value, 100.0f, 1e-3f));
    CHECK (near (map.resolve (1, -5, 0).value, 0.0f, 1e-4f));

    // Monotonic over all 128 values, and always inside the parameter range.
    float prev = -1e9f;
    for (int v = 0; v <= 127; ++v)
    {
        const float x = map.resolve (2, v, 0).value;
        CHECK (x >= prev);
        CHECK (x >= -100.0f && x <= 100.0f);
        prev = x;
    }
}

TEST (cc_map_curve_is_logarithmic_on_hz_knobs)
{
    CcMap map;
    map.assign (5, CcKind::Voice, kCutoff);                                  // 80..16000 Hz
    map.assign (6, CcKind::Voice, static_cast<int> (VoiceParam::SculptSnapFreq)); // 150..1000 Hz
    map.assign (7, CcKind::Voice, static_cast<int> (VoiceParam::SculptFocus));    // 500..6000 Hz
    map.assign (8, CcKind::Voice, static_cast<int> (VoiceParam::EqHpf));    // 20..400 Hz: linear in the host

    CHECK (near (map.resolve (5, 0, 0).value, 80.0f, 1e-2f));
    CHECK (near (map.resolve (5, 127, 0).value, 16000.0f, 1.0f));
    CHECK (near (map.resolve (6, 0, 0).value, 150.0f, 1e-2f));
    CHECK (near (map.resolve (6, 127, 0).value, 1000.0f, 0.1f));
    CHECK (near (map.resolve (7, 0, 0).value, 500.0f, 1e-2f));
    CHECK (near (map.resolve (7, 127, 0).value, 6000.0f, 0.5f));

    // The middle of the knob is the geometric mean. CC 127/2 is not exactly 0.5, so allow one step.
    const float mid = std::sqrt (80.0f * 16000.0f); // 1131 Hz
    const float lo = map.resolve (5, 63, 0).value;
    const float hi = map.resolve (5, 64, 0).value;
    CHECK (lo < mid && mid < hi);
    CHECK (hi / lo < 1.1f);
    // A linear curve would give ~8040 Hz at the middle.
    CHECK (map.resolve (5, 64, 0).value < 1300.0f);

    // Strictly increasing.
    float prev = 0.0f;
    for (int v = 0; v <= 127; ++v)
    {
        const float x = map.resolve (5, v, 0).value;
        CHECK (x > prev);
        prev = x;
    }

    // A non-log Hz knob stays linear.
    CHECK (near (map.resolve (8, 127, 0).value, 400.0f, 1e-2f));
    CHECK (near (map.resolve (8, 64, 0).value, 20.0f + 380.0f * 64.0f / 127.0f, 0.05f));
}

TEST (cc_map_trado_link_preset)
{
    CcMap map;
    map.assign (99, CcKind::Master, static_cast<int> (MasterParam::Glue)); // must be replaced, not kept
    applyTradoLink (map);

    CHECK (map.count() == 4);
    CHECK (map.ccForParam (CcKind::Voice, kDecay) == 1);
    CHECK (map.ccForParam (CcKind::Voice, kTone) == 11);
    CHECK (map.ccForParam (CcKind::Voice, kFilter) == 74);
    CHECK (map.ccForParam (CcKind::Voice, static_cast<int> (VoiceParam::Drive)) == 71);
    CcEntry e;
    CHECK (! map.find (99, e));

    const CcResolved r = map.resolve (74, 127, 3);
    CHECK (r.valid && r.bankIndex == voiceParamIndex (3, VoiceParam::Filter));

    // Applying it twice gives the same map.
    applyTradoLink (map);
    CHECK (map.count() == 4);
    for (const auto& p : kTradoLinkPreset)
        CHECK (CcMap::isValid (p));
}

TEST (cc_map_entries_round_trip_through_entryAt)
{
    CcMap map;
    map.assign (74, CcKind::Voice, kFilter);
    map.assign (20, CcKind::Master, static_cast<int> (MasterParam::Output));

    int seen = 0;
    for (int i = 0; i < kMaxCcMappings; ++i)
    {
        CcEntry e;
        if (! map.entryAt (i, e))
            continue;
        ++seen;
        CHECK (CcMap::isValid (e));
        CcEntry f;
        CHECK (map.find (e.cc, f) && f.kind == e.kind && f.param == e.param);
    }
    CHECK (seen == 2);
    CcEntry e;
    CHECK (! map.entryAt (-1, e));
    CHECK (! map.entryAt (kMaxCcMappings, e));
}
