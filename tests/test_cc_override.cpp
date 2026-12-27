// CC override layer: a CC overrides the bank value, the knob (host value) takes it back.
// The processor wires exactly these calls in processBlock; the JUCE-free layer is tested here.

#include "check.h"
#include "dsp/CcMap.h"
#include "dsp/CcOverride.h"
#include "dsp/DrumEngine.h"

#include <array>
#include <cmath>
#include <memory>
#include <vector>

using namespace reza;
using namespace reza::dsp;

namespace
{
constexpr int kDecay = static_cast<int> (VoiceParam::Decay);

/** What processBlock does once per block: pending releases, then every host value through the override. */
void syncBlock (CcOverride& ov, ParamBank& bank, const std::array<float, kTotalParams>& host)
{
    ov.beginBlock();
    for (int i = 0; i < kTotalParams; ++i)
        bank.set (i, ov.filterHost (i, host[static_cast<std::size_t> (i)]));
}

std::array<float, kTotalParams> hostOf (const ParamBank& bank)
{
    std::array<float, kTotalParams> h {};
    for (int i = 0; i < kTotalParams; ++i)
        h[static_cast<std::size_t> (i)] = bank.get (i);
    return h;
}

/** Energy of one kick hit's tail (0.1 s onwards) with a given Decay value in the bank. */
double tailEnergy (const ParamBank& bank)
{
    constexpr int kFrames = 12000;
    std::vector<float> l (kFrames, 0.0f), r (kFrames, 0.0f);
    float* pl[1] = { l.data() };
    float* pr[1] = { r.data() };

    const auto engineOwner = std::make_unique<DrumEngine>();
    DrumEngine& engine = *engineOwner;
    engine.prepare (48000.0);
    engine.triggerVoice (0, 1.0f, bank);
    engine.processBlockMulti (pl, pr, 1, 0, kFrames, bank);

    double e = 0.0;
    for (int i = 4800; i < kFrames; ++i)
        e += static_cast<double> (l[static_cast<std::size_t> (i)]) * l[static_cast<std::size_t> (i)];
    return e;
}
} // namespace

TEST (cc_override_a_cc_changes_the_output)
{
    CcMap map;
    applyTradoLink (map); // CC 1 -> Decay of the selected voice

    ParamBank bank;
    const auto host = hostOf (bank);
    const int decayIdx = voiceParamIndex (0, VoiceParam::Decay);
    const double before = tailEnergy (bank);

    CcOverride ov;
    syncBlock (ov, bank, host);
    CHECK (ov.handleController (map, 1, 0, 1, 0, bank)); // CC 1 = 0: shortest decay
    CHECK (ov.isActive (decayIdx));
    CHECK (bank.get (decayIdx) == kVoiceParamDescs[kDecay].minVal);

    const double after = tailEnergy (bank);
    CHECK (std::isfinite (after));
    CHECK (after < before * 0.5);

    // The override holds across blocks while the host value does not move
    syncBlock (ov, bank, host);
    syncBlock (ov, bank, host);
    CHECK (ov.isActive (decayIdx));
    CHECK (bank.get (decayIdx) == kVoiceParamDescs[kDecay].minVal);
}

TEST (cc_override_moving_the_knob_releases_it)
{
    CcMap map;
    applyTradoLink (map);
    ParamBank bank;
    auto host = hostOf (bank);
    const int idx = voiceParamIndex (0, VoiceParam::Decay);
    const float knob = host[static_cast<std::size_t> (idx)];

    CcOverride ov;
    syncBlock (ov, bank, host);
    CHECK (ov.handleController (map, 1, 127, 1, 0, bank));
    syncBlock (ov, bank, host);
    CHECK (ov.isActive (idx));
    CHECK (ov.valueOf (idx) == bank.get (idx));
    CHECK (bank.get (idx) != knob);

    // Knob (UI or automation) moves: the host value changes, the override goes and the knob value reaches the bank
    host[static_cast<std::size_t> (idx)] = knob * 0.5f;
    syncBlock (ov, bank, host);
    CHECK (! ov.isActive (idx));
    CHECK (bank.get (idx) == knob * 0.5f);

    // The knob stays in charge until the next CC
    syncBlock (ov, bank, host);
    CHECK (bank.get (idx) == knob * 0.5f);
    CHECK (ov.handleController (map, 1, 127, 1, 0, bank));
    CHECK (ov.isActive (idx));
}

TEST (cc_override_release_requests_voice_change_kit_and_state)
{
    CcMap map;
    applyTradoLink (map);
    ParamBank bank;
    const auto host = hostOf (bank);

    CcOverride ov;
    syncBlock (ov, bank, host);
    CHECK (ov.handleController (map, 74, 20, 1, 3, bank)); // Filter of voice 3
    CHECK (ov.handleController (map, 71, 90, 1, 3, bank)); // Drive of voice 3
    const int filter3 = voiceParamIndex (3, VoiceParam::Filter);
    const int drive3 = voiceParamIndex (3, VoiceParam::Drive);
    CHECK (ov.isActive (filter3) && ov.isActive (drive3));
    CHECK (bank.get (filter3) != host[static_cast<std::size_t> (filter3)]);

    // Nothing happens until the audio thread starts its next block
    ov.requestRelease();
    CHECK (ov.isActive (filter3));
    syncBlock (ov, bank, host);
    CHECK (! ov.isActive (filter3) && ! ov.isActive (drive3));
    CHECK (bank.get (filter3) == host[static_cast<std::size_t> (filter3)]);
    CHECK (bank.get (drive3) == host[static_cast<std::size_t> (drive3)]);

    // One request is consumed once
    CHECK (ov.handleController (map, 74, 20, 1, 3, bank));
    syncBlock (ov, bank, host);
    CHECK (ov.isActive (filter3));
}

TEST (cc_override_ignores_reserved_ccs_unmapped_ccs_and_other_channels)
{
    CcMap map;
    applyTradoLink (map);
    ParamBank bank;
    const auto host = hostOf (bank);
    CcOverride ov;
    syncBlock (ov, bank, host);

    for (const int cc : { 120, 121, 123, 2, 64, 127 })
        CHECK (! ov.handleController (map, cc, 100, 1, 0, bank));
    for (int i = 0; i < kTotalParams; ++i)
        CHECK (! ov.isActive (i));

    bank.setMidiChannel (5); // global channel filter
    CHECK (! ov.handleController (map, 74, 100, 1, 0, bank));
    CHECK (ov.handleController (map, 74, 100, 5, 0, bank));

    // A voice out of range resolves to nothing
    CcOverride ov2;
    bank.setMidiChannel (0);
    CHECK (! ov2.handleController (map, 74, 100, 1, kNumVoices, bank));
    CHECK (! ov2.handleController (map, 74, 100, 1, -1, bank));
}

TEST (cc_override_master_entry_and_message_thread_reads)
{
    CcMap map;
    map.assign (20, CcKind::Master, static_cast<int> (MasterParam::Drive));
    ParamBank bank;
    const auto host = hostOf (bank);
    CcOverride ov;
    syncBlock (ov, bank, host);

    CHECK (ov.handleController (map, 20, 127, 1, 7, bank)); // voice is irrelevant for master entries
    const int idx = masterParamIndex (MasterParam::Drive);
    CHECK (ov.isActive (idx));
    CHECK (bank.get (idx) == kMasterParamDescs[static_cast<std::size_t> (MasterParam::Drive)].maxVal);
    CHECK (! ov.isActive (-1) && ! ov.isActive (kTotalParams));
}
