#pragma once

// Message-thread session utilities for Reza:
// - Persistent UI Scale preferences (85%, 100%, 125%, 150%)
// - A/B Compare state slots (A, B, Copy A->B / B->A)
// - Global bounded Undo / Redo history with transaction grouping
//
// Pure C++17 with zero JUCE dependency so reza_tests can verify all invariants directly.
// NEVER access these classes from the audio thread (processBlock).

#include "RezaFactoryKits.h"
#include "RezaParams.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

namespace reza
{

inline constexpr std::array<float, 4> kAllowedUiScales {{ 0.85f, 1.00f, 1.25f, 1.50f }};

// Zoom applied on top of the user scale: the 980x640 logical layout is drawn at 1225x800 when the user picks 100 %.
// Menus and saved preferences keep using the user scale.
inline constexpr float kUiBaseScale = 1.25f;

inline float normalizeUiScale (float rawScale) noexcept
{
    if (! std::isfinite (rawScale))
        return 1.00f;

    float bestScale = 1.00f;
    float bestDist = 1.0e9f;
    for (float candidate : kAllowedUiScales)
    {
        const float dist = std::fabs (rawScale - candidate);
        if (dist < bestDist)
        {
            bestDist = dist;
            bestScale = candidate;
        }
    }
    return bestScale;
}

// Logical-to-window factor for a user scale.
inline float uiVisualScale (float userScale) noexcept
{
    return normalizeUiScale (userScale) * kUiBaseScale;
}

inline int uiScalePercent (float scale) noexcept
{
    return static_cast<int> (std::lround (normalizeUiScale (scale) * 100.0f));
}

struct UserPreferences
{
    float uiScale = 1.00f;
};

inline bool saveUserPreferences (const std::filesystem::path& filePath, const UserPreferences& prefs)
{
    std::error_code ec;
    const auto parent = filePath.parent_path();
    if (! parent.empty() && ! std::filesystem::exists (parent, ec))
    {
        if (! std::filesystem::create_directories (parent, ec))
            return false;
    }

    const int pct = uiScalePercent (prefs.uiScale);
    std::ostringstream oss;
    oss << "<REZA_PREFS version=\"1\" uiScalePercent=\"" << pct << "\"/>\n";

    auto tmpPath = filePath;
    tmpPath += ".tmp";
    {
        std::ofstream out (tmpPath, std::ios::binary | std::ios::trunc);
        if (! out.is_open())
            return false;
        out << oss.str();
        out.flush();
        if (! out.good())
            return false;
    }

    std::filesystem::rename (tmpPath, filePath, ec);
    if (ec)
    {
        std::filesystem::remove (tmpPath, ec);
        return false;
    }
    return true;
}

inline bool loadUserPreferences (const std::filesystem::path& filePath, UserPreferences& outPrefs)
{
    std::error_code ec;
    if (! std::filesystem::is_regular_file (filePath, ec))
        return false;

    std::ifstream in (filePath, std::ios::binary);
    if (! in.is_open())
        return false;

    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();

    if (text.find ("<REZA_PREFS") == std::string::npos
        || text.find ("version=\"1\"") == std::string::npos)
    {
        return false;
    }

    const std::string key = "uiScalePercent=\"";
    const auto pos = text.find (key);
    if (pos == std::string::npos)
        return false;

    const auto start = pos + key.size();
    const auto end = text.find ('"', start);
    if (end == std::string::npos || end == start)
        return false;

    const std::string valStr = text.substr (start, end - start);
    for (char c : valStr)
    {
        if (c < '0' || c > '9')
            return false;
    }

    int pct = 0;
    try
    {
        pct = std::stoi (valStr);
    }
    catch (...)
    {
        return false;
    }

    if (pct != 85 && pct != 100 && pct != 125 && pct != 150)
        return false;

    outPrefs.uiScale = normalizeUiScale (static_cast<float> (pct) / 100.0f);
    return true;
}

// ============================================================================
// A / B Compare State (message-thread only)
// ============================================================================

enum class AbSlot
{
    A = 0,
    B = 1
};

class AbCompareState
{
public:
    struct SlotData
    {
        KitSnapshot snapshot = KitSnapshot::makeDefault();
        std::string kitName { "Reza Signature" };
    };

    AbCompareState()
    {
        reset (factory_kits::all().front().build() /* Reza Signature */, "Reza Signature");
    }

    void reset (const KitSnapshot& snap, const std::string& kitName)
    {
        activeSlot = AbSlot::A;
        const std::string cleanName = kitName.empty() ? "Custom" : kitName;
        slots[0] = { snap, cleanName };
        slots[1] = { snap, cleanName };
    }

    AbSlot getActiveSlot() const noexcept { return activeSlot; }

    /**
     * Switches between Slot A and Slot B:
     * captures current live state into the currently active slot, then outputs the target slot's state.
     * Returns false if target == activeSlot.
     */
    bool switchToSlot (AbSlot target, KitSnapshot& inOutSnap, std::string& inOutKitName)
    {
        if (target == activeSlot)
            return false;

        const auto curIdx = static_cast<std::size_t> (activeSlot);
        const auto dstIdx = static_cast<std::size_t> (target);

        slots[curIdx].snapshot = inOutSnap;
        slots[curIdx].kitName  = inOutKitName.empty() ? "Custom" : inOutKitName;

        activeSlot   = target;
        inOutSnap    = slots[dstIdx].snapshot;
        inOutKitName = slots[dstIdx].kitName;
        return true;
    }

    /** Copies the current live state into the active slot and mirrors it to the other slot. */
    void copyActiveToOther (const KitSnapshot& currentSnap, const std::string& currentKitName)
    {
        const auto curIdx   = static_cast<std::size_t> (activeSlot);
        const auto otherIdx = 1u - curIdx;

        slots[curIdx].snapshot = currentSnap;
        slots[curIdx].kitName  = currentKitName.empty() ? "Custom" : currentKitName;
        slots[otherIdx]        = slots[curIdx];
    }

    const SlotData& getSlotData (AbSlot slot) const noexcept
    {
        return slots[static_cast<std::size_t> (slot)];
    }

private:
    AbSlot activeSlot = AbSlot::A;
    std::array<SlotData, 2> slots {};
};

// ============================================================================
// Saved-kit baselines (message-thread only)
// ============================================================================

/**
 * Remembers, per kit name, the content last loaded or saved. The live kit is "modified" when it differs from the
 * baseline of its current name, or when that name has none (e.g. a diced kit). Keying by name keeps the answer
 * right across Undo/Redo and A/B, which bring back older names together with their content.
 */
class KitBaselines
{
public:
    // Host parameters move in steps of 0.01, so anything closer than this is the same setting.
    static constexpr float kValueTolerance = 1.0e-3f;

    void clear()
    {
        baselines.clear();
        unfiled.clear();
    }

    void markClean (const std::string& kitName, const KitSnapshot& snap)
    {
        baselines[kitName] = snap;
        unfiled.erase (kitName);
    }

    // A kit that came over Link under another name than the loaded one: no file holds it yet, whatever files
    // have that name. It stays so until a kit of that name is loaded or saved.
    void markUnfiled (const std::string& kitName) { unfiled.insert (kitName); }
    bool isUnfiled (const std::string& kitName) const { return unfiled.count (kitName) != 0; }

    bool isModified (const std::string& kitName, const KitSnapshot& live) const
    {
        const auto it = baselines.find (kitName);
        if (isUnfiled (kitName) || it == baselines.end())
            return true;

        const auto& saved = it->second;
        if (saved.midiChannel != live.midiChannel
            || saved.midiNotes != live.midiNotes
            || saved.chokeGroups != live.chokeGroups
            || saved.outputBuses != live.outputBuses
            || saved.samplePaths != live.samplePaths)
        {
            return true;
        }

        for (std::size_t i = 0; i < live.values.size(); ++i)
            if (std::fabs (saved.values[i] - live.values[i]) > kValueTolerance)
                return true;
        return false;
    }

private:
    std::map<std::string, KitSnapshot> baselines;
    std::set<std::string> unfiled;
};

// ============================================================================
// Global Bounded Undo / Redo History (message-thread only)
// ============================================================================

class GlobalUndoHistory
{
public:
    static constexpr std::size_t kDefaultMaxSteps = 48;

    struct Entry
    {
        KitSnapshot snapshot = KitSnapshot::makeDefault();
        std::string kitName;
        std::string actionLabel;
    };

    explicit GlobalUndoHistory (std::size_t maxHistorySteps = kDefaultMaxSteps)
        : maxSteps (std::max<std::size_t> (1u, maxHistorySteps))
    {
    }

    static bool snapshotsEqual (const KitSnapshot& a, const KitSnapshot& b) noexcept
    {
        if (a.midiChannel != b.midiChannel)
            return false;
        if (a.midiNotes != b.midiNotes
            || a.chokeGroups != b.chokeGroups
            || a.outputBuses != b.outputBuses
            || a.samplePaths != b.samplePaths)
        {
            return false;
        }
        for (std::size_t i = 0; i < a.values.size(); ++i)
        {
            if (std::fabs (a.values[i] - b.values[i]) > 1.0e-5f)
                return false;
        }
        return true;
    }

    bool canUndo() const noexcept { return ! undoStack.empty(); }
    bool canRedo() const noexcept { return ! redoStack.empty(); }
    std::size_t undoCount() const noexcept { return undoStack.size(); }
    std::size_t redoCount() const noexcept { return redoStack.size(); }
    std::size_t maxHistorySize() const noexcept { return maxSteps; }
    bool isInTransaction() const noexcept { return transactionDepth > 0; }

    std::string nextUndoLabel() const
    {
        return undoStack.empty() ? std::string {} : undoStack.back().actionLabel;
    }

    std::string nextRedoLabel() const
    {
        return redoStack.empty() ? std::string {} : redoStack.back().actionLabel;
    }

    void clear()
    {
        undoStack.clear();
        redoStack.clear();
        transactionDepth = 0;
    }

    void cancelTransaction() noexcept
    {
        transactionDepth = 0;
    }

    /** Begins an undoable transaction (supports re-entrant nesting; outermost commit records 1 step). */
    void beginTransaction (const KitSnapshot& beforeSnap,
                           const std::string& beforeKitName,
                           std::string label)
    {
        if (transactionDepth == 0)
        {
            pendingBefore.snapshot    = beforeSnap;
            pendingBefore.kitName     = beforeKitName;
            pendingBefore.actionLabel = std::move (label);
        }
        ++transactionDepth;
    }

    /** Commits the outermost transaction if the snapshot or kit name actually changed. */
    bool commitTransaction (const KitSnapshot& afterSnap, const std::string& afterKitName)
    {
        if (transactionDepth <= 0)
            return false;

        --transactionDepth;
        if (transactionDepth > 0)
            return false;

        if (snapshotsEqual (pendingBefore.snapshot, afterSnap) && pendingBefore.kitName == afterKitName)
            return false;

        pushUndoEntry (std::move (pendingBefore));
        redoStack.clear();
        return true;
    }

    /** Convenience helper for discrete non-nested edits. */
    bool recordChange (const KitSnapshot& beforeSnap,
                       const std::string& beforeKitName,
                       const KitSnapshot& afterSnap,
                       const std::string& afterKitName,
                       std::string label)
    {
        if (snapshotsEqual (beforeSnap, afterSnap) && beforeKitName == afterKitName)
            return false;

        pushUndoEntry ({ beforeSnap, beforeKitName, std::move (label) });
        redoStack.clear();
        return true;
    }

    bool undo (const KitSnapshot& currentSnap,
               const std::string& currentKitName,
               KitSnapshot& outSnap,
               std::string& outKitName)
    {
        if (undoStack.empty())
            return false;

        transactionDepth = 0;
        Entry prev = std::move (undoStack.back());
        undoStack.pop_back();

        pushRedoEntry ({ currentSnap, currentKitName, prev.actionLabel });
        outSnap    = std::move (prev.snapshot);
        outKitName = std::move (prev.kitName);
        return true;
    }

    bool redo (const KitSnapshot& currentSnap,
               const std::string& currentKitName,
               KitSnapshot& outSnap,
               std::string& outKitName)
    {
        if (redoStack.empty())
            return false;

        transactionDepth = 0;
        Entry next = std::move (redoStack.back());
        redoStack.pop_back();

        pushUndoEntry ({ currentSnap, currentKitName, next.actionLabel });
        outSnap    = std::move (next.snapshot);
        outKitName = std::move (next.kitName);
        return true;
    }

private:
    void pushUndoEntry (Entry entry)
    {
        undoStack.push_back (std::move (entry));
        while (undoStack.size() > maxSteps)
            undoStack.pop_front();
    }

    void pushRedoEntry (Entry entry)
    {
        redoStack.push_back (std::move (entry));
        while (redoStack.size() > maxSteps)
            redoStack.pop_front();
    }

    std::size_t maxSteps = kDefaultMaxSteps;
    std::deque<Entry> undoStack;
    std::deque<Entry> redoStack;
    Entry pendingBefore {};
    int transactionDepth = 0;
};

} // namespace reza
