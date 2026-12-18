// MIDI Learn state: one learn at a time (pad note or knob CC), the audio thread only notes the
// CC, the message thread writes the map. Pure logic; the editor and processor only call these functions.

#include "check.h"
#include "dsp/CcMap.h"
#include "dsp/CcOverride.h"
#include "dsp/MidiLearn.h"

using namespace reza;
using namespace reza::dsp;

namespace
{
constexpr int kDecay = static_cast<int> (VoiceParam::Decay);
constexpr int kDrive = static_cast<int> (MasterParam::Drive);
} // namespace

TEST (midi_learn_captures_the_first_cc_and_leaves_the_map_to_the_message_thread)
{
    MidiLearn learn;
    CcMap map;
    ParamBank bank;

    CHECK (! learn.captureCc (74, 1, bank)); // nothing armed: the CC goes on to the override layer
    CHECK (learn.armCc (CcKind::Voice, kDecay));
    CHECK (learn.ccArmed());

    CHECK (learn.captureCc (74, 1, bank));   // noted
    CHECK (! learn.captureCc (11, 1, bank)); // the first one wins until the message thread takes it
    CHECK (map.count() == 0);                // the audio thread never writes the map

    int cc = -1, param = -1;
    CcKind kind = CcKind::Master;
    CHECK (learn.takeCcCapture (cc, kind, param));
    CHECK (cc == 74 && kind == CcKind::Voice && param == kDecay);
    CHECK (! learn.ccArmed());                // taking it ends the learn
    CHECK (! learn.takeCcCapture (cc, kind, param));
    CHECK (! learn.captureCc (11, 1, bank));
}

TEST (midi_learn_ignores_reserved_ccs_and_other_channels)
{
    MidiLearn learn;
    ParamBank bank;
    bank.setMidiChannel (3);
    learn.armCc (CcKind::Voice, kDecay);

    CHECK (! learn.captureCc (74, 1, bank));  // other channel
    for (const int reserved : { 120, 121, 123 })
        CHECK (! learn.captureCc (reserved, 3, bank));
    int cc = 0, param = 0;
    CcKind kind = CcKind::Voice;
    CHECK (! learn.takeCcCapture (cc, kind, param));
    CHECK (learn.ccArmed());                  // still waiting

    CHECK (learn.captureCc (74, 3, bank));
    CHECK (learn.takeCcCapture (cc, kind, param) && cc == 74);
}

TEST (midi_learn_one_learn_at_a_time)
{
    MidiLearn learn;
    ParamBank bank;

    learn.armNote (5);
    CHECK (learn.noteVoice() == 5);
    CHECK (learn.armCc (CcKind::Master, kDrive)); // the CC learn drops the note learn
    CHECK (learn.noteVoice() == -1 && learn.ccArmed());

    learn.armNote (2);                            // and the other way round
    CHECK (learn.noteVoice() == 2 && ! learn.ccArmed());
    CHECK (! learn.captureCc (74, 1, bank));

    learn.armCc (CcKind::Voice, kDecay);
    learn.captureCc (74, 1, bank);
    learn.armNote (1);                            // a CC already noted but not taken is dropped too
    int cc = 0, param = 0;
    CcKind kind = CcKind::Voice;
    CHECK (! learn.takeCcCapture (cc, kind, param));

    learn.armNote (7);
    learn.endNote();
    CHECK (learn.noteVoice() == -1);
    learn.armNote (99);                           // out of range = cancel
    CHECK (learn.noteVoice() == -1);
}

TEST (midi_learn_cancel_and_non_assignable_targets)
{
    MidiLearn learn;
    ParamBank bank;
    CHECK (! learn.armCc (CcKind::Voice, static_cast<int> (VoiceParam::Mute))); // not a Float parameter
    CHECK (! learn.armCc (CcKind::Voice, -1));
    CHECK (! learn.ccArmed());

    learn.armCc (CcKind::Master, kDrive);
    CcKind kind = CcKind::Voice;
    int param = 0;
    CHECK (learn.ccTarget (kind, param) && kind == CcKind::Master && param == kDrive);

    learn.captureCc (20, 1, bank);
    learn.cancel();                               // Esc / another click while the CC is in flight
    int cc = 0;
    CHECK (! learn.takeCcCapture (cc, kind, param));
    CHECK (! learn.ccTarget (kind, param));
}

TEST (midi_learn_full_flow_assign_flash_and_clear)
{
    MidiLearn learn;
    CcMap map;
    CcOverride ov;
    ParamBank bank;

    // learn Decay <- CC 74, then the same CC moves it and the badge hit counter ticks
    learn.armCc (CcKind::Voice, kDecay);
    CHECK (learn.captureCc (74, 1, bank));
    int cc = 0, param = 0;
    CcKind kind = CcKind::Voice;
    CHECK (learn.takeCcCapture (cc, kind, param));
    CHECK (map.assign (cc, kind, param) == CcAssignResult::Ok);
    CHECK (map.ccForParam (CcKind::Voice, kDecay) == 74);

    const int idx = voiceParamIndex (0, VoiceParam::Decay);
    CHECK (ov.hitCount (idx) == 0u);
    CHECK (ov.handleController (map, 74, 90, 1, 0, bank));
    CHECK (ov.hitCount (idx) == 1u && ov.isActive (idx));
    CHECK (ov.handleController (map, 74, 20, 1, 0, bank));
    CHECK (ov.hitCount (idx) == 2u);
    CHECK (ov.hitCount (-1) == 0u && ov.hitCount (kTotalParams) == 0u);

    // learning another knob with the same CC steals the link; the old destination loses its badge
    learn.armCc (CcKind::Master, kDrive);
    CHECK (learn.captureCc (74, 1, bank));
    CHECK (learn.takeCcCapture (cc, kind, param));
    CHECK (map.assign (cc, kind, param) == CcAssignResult::Ok);
    CHECK (map.ccForParam (CcKind::Voice, kDecay) == -1);
    CHECK (map.ccForParam (CcKind::Master, kDrive) == 74);

    CHECK (map.removeParam (CcKind::Master, kDrive)); // Clear MIDI Learn
    CHECK (map.count() == 0);
}
