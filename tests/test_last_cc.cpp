// Last CC monitor and Trado Link as the Settings button uses it. Pure logic.

#include "check.h"
#include "dsp/CcMap.h"
#include "dsp/LastCc.h"

using namespace reza;
using namespace reza::dsp;

TEST (last_cc_starts_empty_and_keeps_cc_value_and_channel)
{
    LastCc last;
    CHECK (! last.read().valid);

    last.note (74, 93, 1);
    auto s = last.read();
    CHECK (s.valid && s.cc == 74 && s.value == 93 && s.channel == 1);

    last.note (127, 0, 16);
    s = last.read();
    CHECK (s.valid && s.cc == 127 && s.value == 0 && s.channel == 16);

    last.note (200, -5, 40); // out of range: clamped, never corrupts the other fields
    s = last.read();
    CHECK (s.cc == 127 && s.value == 0 && s.channel == 16);

    last.reset();
    CHECK (! last.read().valid);
}

TEST (last_cc_sequence_changes_with_every_message_even_if_identical)
{
    LastCc last;
    last.note (1, 64, 1);
    const auto a = last.read();
    last.note (1, 64, 1);
    const auto b = last.read();
    CHECK (a.cc == b.cc && a.value == b.value && a.channel == b.channel);
    CHECK (a.seq != b.seq);
}

TEST (last_cc_reports_reserved_ccs_too)
{
    LastCc last;
    last.note (123, 0, 3); // not assignable, but the monitor shows every CC
    const auto s = last.read();
    CHECK (s.valid && s.cc == 123 && s.channel == 3);
}

TEST (trado_link_button_leaves_exactly_the_four_cc_of_the_spec)
{
    CcMap map;
    CHECK (map.assign (20, CcKind::Master, static_cast<int> (MasterParam::Drive)) == CcAssignResult::Ok);
    CHECK (map.assign (1, CcKind::Voice, static_cast<int> (VoiceParam::Punch)) == CcAssignResult::Ok);

    applyTradoLink (map);
    CHECK (map.count() == 4);

    struct Want { int cc; VoiceParam p; };
    const Want want[] = { { 1, VoiceParam::Decay }, { 11, VoiceParam::Tone }, { 74, VoiceParam::Filter }, { 71, VoiceParam::Drive } };
    for (const auto& w : want)
    {
        CcEntry e;
        CHECK (map.find (w.cc, e));
        CHECK (e.kind == CcKind::Voice && e.param == static_cast<int> (w.p));
    }
    CHECK (map.ccForParam (CcKind::Master, static_cast<int> (MasterParam::Drive)) < 0);

    CHECK (map.removeCc (74));  // the x of the table
    CHECK (map.count() == 3);
    map.clear();                // Clear all
    CHECK (map.count() == 0);
}
