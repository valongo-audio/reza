#include "check.h"
#include "RezaFactoryKits.h"
#include "RezaSessionTools.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>

using namespace reza;

TEST (kit_baselines_tell_unsaved_changes)
{
    const auto saved = factory_kits::byId ("classic-club")->build();
    KitBaselines baselines;
    CHECK (baselines.isModified ("Classic Club", saved)); // no saved version yet

    baselines.markClean ("Classic Club", saved);
    CHECK (! baselines.isModified ("Classic Club", saved));
    CHECK (baselines.isModified ("Classic Club (Rnd)", saved)); // a name that was never saved

    const auto volIndex = static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Volume));
    auto live = saved;
    live.values[volIndex] += 0.0004f; // below the step of a host parameter
    CHECK (! baselines.isModified ("Classic Club", live));
    live.values[volIndex] = saved.values[volIndex] - 0.01f;
    CHECK (baselines.isModified ("Classic Club", live));
    live.values[volIndex] = saved.values[volIndex]; // back to the saved value
    CHECK (! baselines.isModified ("Classic Club", live));

    // Everything a .rezakit stores counts, not only the knobs
    const auto changes = [&] (auto edit)
    {
        auto snap = saved;
        edit (snap);
        return baselines.isModified ("Classic Club", snap);
    };
    CHECK (changes ([] (KitSnapshot& s) { s.midiChannel = s.midiChannel == 10 ? 1 : 10; }));
    CHECK (changes ([] (KitSnapshot& s) { s.midiNotes[0] += 1; }));
    CHECK (changes ([] (KitSnapshot& s) { s.chokeGroups[0] = s.chokeGroups[0] == 2 ? 1 : 2; }));
    CHECK (changes ([] (KitSnapshot& s) { s.outputBuses[0] = 1; }));
    CHECK (changes ([] (KitSnapshot& s) { s.samplePaths[0] = "/tmp/layer.wav"; }));

    baselines.markClean ("Classic Club", live);
    baselines.clear();
    CHECK (baselines.isModified ("Classic Club", saved));
}

TEST (kit_that_came_over_link_stays_unfiled_until_loaded_or_saved)
{
    const auto mine = factory_kits::byId ("classic-club")->build();
    KitBaselines baselines;
    baselines.markClean ("Dark Techno", mine);
    CHECK (! baselines.isUnfiled ("Dark Techno"));

    // Another kit arrives under the name of one that was loaded before: it is not that file's kit.
    baselines.markUnfiled ("Dark Techno");
    CHECK (baselines.isUnfiled ("Dark Techno"));
    CHECK (baselines.isModified ("Dark Techno", mine));
    CHECK (! baselines.isUnfiled ("Classic Club"));

    baselines.markClean ("Dark Techno", mine); // loaded from its file, or saved
    CHECK (! baselines.isUnfiled ("Dark Techno"));
    CHECK (! baselines.isModified ("Dark Techno", mine));

    baselines.markUnfiled ("Dark Techno");
    baselines.clear();
    CHECK (! baselines.isUnfiled ("Dark Techno"));
}

TEST (ab_compare_slot_switching_and_copy)
{
    const auto initSnap = factory_kits::byId ("classic-club")->build();
    AbCompareState ab;
    ab.reset (initSnap, "Classic Club");
    CHECK (ab.getActiveSlot() == AbSlot::A);

    // Edit live state in Slot A (params, engine, MIDI note, choke, direct out, sample path, kit name)
    auto liveSnap = initSnap;
    std::string liveName = "Slot A Techno";
    liveSnap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Tune))]  = -3.5f;
    liveSnap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Glue))]   = 64.0f;
    liveSnap.midiNotes[0]   = 38;
    liveSnap.chokeGroups[1] = 2;
    liveSnap.outputBuses[0] = 1;
    liveSnap.samplePaths[0] = "/tmp/kick_layer.wav";

    // Switching to already-active slot A must be a no-op
    CHECK (! ab.switchToSlot (AbSlot::A, liveSnap, liveName));

    // Switch A -> B: saves A, restores initial B
    CHECK (ab.switchToSlot (AbSlot::B, liveSnap, liveName));
    CHECK (ab.getActiveSlot() == AbSlot::B);
    CHECK (liveName == "Classic Club");
    CHECK (GlobalUndoHistory::snapshotsEqual (liveSnap, initSnap));

    // Edit Slot B independently
    liveName = "Slot B Industrial";
    liveSnap.values[static_cast<std::size_t> (voiceParamIndex (1, VoiceParam::Drive))] = 75.0f;
    liveSnap.outputBuses[1] = 2;
    liveSnap.samplePaths[1] = "/tmp/snare_layer.aiff";

    // Switch B -> A: saves B, restores A bit-for-bit
    CHECK (ab.switchToSlot (AbSlot::A, liveSnap, liveName));
    CHECK (ab.getActiveSlot() == AbSlot::A);
    CHECK (liveName == "Slot A Techno");
    CHECK (std::fabs (liveSnap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Tune))] - (-3.5f)) < 1e-5f);
    CHECK (std::fabs (liveSnap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Glue))] - 64.0f) < 1e-5f);
    CHECK (liveSnap.midiNotes[0] == 38);
    CHECK (liveSnap.chokeGroups[1] == 2);
    CHECK (liveSnap.outputBuses[0] == 1);
    CHECK (liveSnap.samplePaths[0] == "/tmp/kick_layer.wav");

    // Copy A -> B while A is active, then switch to B and verify exact match
    ab.copyActiveToOther (liveSnap, liveName);
    const auto expectedCopied = liveSnap;
    CHECK (ab.switchToSlot (AbSlot::B, liveSnap, liveName));
    CHECK (ab.getActiveSlot() == AbSlot::B);
    CHECK (liveName == "Slot A Techno");
    CHECK (GlobalUndoHistory::snapshotsEqual (liveSnap, expectedCopied));

    // Modify B, copy B -> A, switch to A and verify exact match
    liveSnap.values[static_cast<std::size_t> (voiceParamIndex (3, VoiceParam::Decay))] = 18.0f;
    liveName = "Copied Back From B";
    ab.copyActiveToOther (liveSnap, liveName);
    const auto expectedFromB = liveSnap;
    CHECK (ab.switchToSlot (AbSlot::A, liveSnap, liveName));
    CHECK (ab.getActiveSlot() == AbSlot::A);
    CHECK (liveName == "Copied Back From B");
    CHECK (GlobalUndoHistory::snapshotsEqual (liveSnap, expectedFromB));
}

TEST (global_undo_redo_multi_step_transaction_grouping_and_redo_clear)
{
    GlobalUndoHistory history;
    CHECK (! history.canUndo());
    CHECK (! history.canRedo());

    auto snap0 = factory_kits::byId ("session-house")->build();
    std::string name0 = "Session House";

    // 1. Knob drag transaction (multiple intermediate mutations -> 1 single Undo step)
    auto liveSnap = snap0;
    std::string liveName = name0;
    history.beginTransaction (liveSnap, liveName, "Edit Tune");
    liveSnap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Tune))] = 1.0f;
    liveSnap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Tune))] = 2.5f;
    liveSnap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Tune))] = 4.0f;
    CHECK (history.commitTransaction (liveSnap, liveName));
    CHECK (history.undoCount() == 1u);
    CHECK (history.nextUndoLabel() == "Edit Tune");
    const auto snap1 = liveSnap;

    // 2. No-op transaction (click without changing value) must NOT push an undo step
    history.beginTransaction (liveSnap, liveName, "No-Op");
    CHECK (! history.commitTransaction (liveSnap, liveName));
    CHECK (history.undoCount() == 1u);

    // 3. Nested transaction (e.g. Reset Mixer changing many params -> 1 Undo step)
    history.beginTransaction (liveSnap, liveName, "Reset Mixer");
    history.beginTransaction (liveSnap, liveName, "Inner Param");
    liveSnap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Volume))] = -6.0f;
    CHECK (! history.commitTransaction (liveSnap, liveName)); // inner commit waits for outer
    liveSnap.values[static_cast<std::size_t> (voiceParamIndex (1, VoiceParam::Pan))] = 25.0f;
    CHECK (history.commitTransaction (liveSnap, liveName));  // outer commit records 1 step
    CHECK (history.undoCount() == 2u);
    CHECK (history.nextUndoLabel() == "Reset Mixer");
    const auto snap2 = liveSnap;

    // 4. Discrete kit change
    const auto before3 = liveSnap;
    const auto beforeName3 = liveName;
    liveSnap = factory_kits::byId ("classic-club")->build();
    liveName = "Classic Club";
    CHECK (history.recordChange (before3, beforeName3, liveSnap, liveName, "Load Kit"));
    CHECK (history.undoCount() == 3u);
    const auto snap3 = liveSnap;

    // Undo all 3 steps
    KitSnapshot outSnap;
    std::string outName;
    CHECK (history.undo (liveSnap, liveName, outSnap, outName));
    liveSnap = outSnap; liveName = outName;
    CHECK (GlobalUndoHistory::snapshotsEqual (liveSnap, snap2));
    CHECK (liveName == name0);
    CHECK (history.redoCount() == 1u);

    CHECK (history.undo (liveSnap, liveName, outSnap, outName));
    liveSnap = outSnap; liveName = outName;
    CHECK (GlobalUndoHistory::snapshotsEqual (liveSnap, snap1));
    CHECK (history.redoCount() == 2u);

    // Redo 1 step -> back to snap2
    CHECK (history.redo (liveSnap, liveName, outSnap, outName));
    liveSnap = outSnap; liveName = outName;
    CHECK (GlobalUndoHistory::snapshotsEqual (liveSnap, snap2));
    CHECK (history.redoCount() == 1u);
    CHECK (history.undoCount() == 2u);

    // New edit after Undo/Redo must clear the Redo stack
    const auto beforeNew = liveSnap;
    liveSnap.values[static_cast<std::size_t> (voiceParamIndex (2, VoiceParam::Decay))] = 88.0f;
    CHECK (history.recordChange (beforeNew, liveName, liveSnap, liveName, "Edit Decay"));
    CHECK (! history.canRedo());
    CHECK (history.redoCount() == 0u);
    CHECK (history.undoCount() == 3u);

    // Unused variable silence for snap3 check via fresh redo test
    CHECK (! GlobalUndoHistory::snapshotsEqual (snap3, snap0));
}

TEST (global_undo_redo_bounded_stack_limit)
{
    GlobalUndoHistory history (GlobalUndoHistory::kDefaultMaxSteps);
    auto liveSnap = factory_kits::byId ("classic-club")->build();
    const std::string name = "Classic Club";
    const int tuneIdx = voiceParamIndex (0, VoiceParam::Tune);

    // Push 68 distinct steps (exceeding 48-step cap)
    for (int step = 1; step <= 68; ++step)
    {
        const auto prev = liveSnap;
        liveSnap.values[static_cast<std::size_t> (tuneIdx)] = -12.0f + static_cast<float> (step) * 0.25f;
        CHECK (history.recordChange (prev, name, liveSnap, name, "Step " + std::to_string (step)));
    }

    CHECK (history.undoCount() == GlobalUndoHistory::kDefaultMaxSteps);

    int undoneCount = 0;
    KitSnapshot outSnap;
    std::string outName;
    while (history.undo (liveSnap, name, outSnap, outName))
    {
        liveSnap = outSnap;
        ++undoneCount;
    }

    CHECK (undoneCount == static_cast<int> (GlobalUndoHistory::kDefaultMaxSteps));
    CHECK (! history.canUndo());
    CHECK (history.redoCount() == GlobalUndoHistory::kDefaultMaxSteps);

    // Oldest retained state should correspond to step 20 (68 - 48)
    const float expectedOldestTune = -12.0f + 20.0f * 0.25f;
    CHECK (std::fabs (liveSnap.values[static_cast<std::size_t> (tuneIdx)] - expectedOldestTune) < 1e-4f);
}

TEST (ui_scale_preferences_roundtrip_and_strict_validation)
{
    // 100 % in the menu draws the layout at the base zoom; menus and preferences keep the user percentage.
    CHECK (uiVisualScale (1.00f) == kUiBaseScale);
    CHECK (uiVisualScale (1.50f) == 1.50f * kUiBaseScale);
    CHECK (uiVisualScale (2.50f) == 1.50f * kUiBaseScale);
    CHECK (uiScalePercent (0.85f) == 85);
    CHECK (uiScalePercent (1.00f) == 100);
    CHECK (uiScalePercent (1.25f) == 125);
    CHECK (uiScalePercent (1.50f) == 150);
    CHECK (uiScalePercent (0.40f) == 85);
    CHECK (uiScalePercent (2.50f) == 150);
    CHECK (uiScalePercent (std::numeric_limits<float>::quiet_NaN()) == 100);

    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "reza_test_prefs_dir";
    std::error_code ec;
    std::filesystem::remove_all (tmpDir, ec);
    const std::filesystem::path prefsFile = tmpDir / "preferences.xml";

    // Missing file returns false and leaves default 1.00f intact
    UserPreferences loaded;
    CHECK (! loadUserPreferences (prefsFile, loaded));
    CHECK (uiScalePercent (loaded.uiScale) == 100);

    for (float scale : kAllowedUiScales)
    {
        UserPreferences toSave;
        toSave.uiScale = scale;
        CHECK (saveUserPreferences (prefsFile, toSave));

        UserPreferences readBack;
        CHECK (loadUserPreferences (prefsFile, readBack));
        CHECK (uiScalePercent (readBack.uiScale) == uiScalePercent (scale));
    }

    // Invalid scale value in file must be rejected and preserve previous value
    {
        std::ofstream bad (prefsFile, std::ios::binary | std::ios::trunc);
        bad << "<REZA_PREFS version=\"1\" uiScalePercent=\"200\"/>\n";
    }
    loaded.uiScale = 1.25f;
    CHECK (! loadUserPreferences (prefsFile, loaded));
    CHECK (uiScalePercent (loaded.uiScale) == 125);

    std::filesystem::remove_all (tmpDir, ec);
}
