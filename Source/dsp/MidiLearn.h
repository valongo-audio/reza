#pragma once

// MIDI Learn state: at most ONE learn at a time, either the note of a pad or the CC of a
// knob. Pure C++17, zero JUCE dependency; atomics only, so the audio thread never allocates or locks.
//
// Threads: arm*/cancel()/takeCcCapture() belong to the message thread (UI and the editor timer). captureCc()
// belongs to the audio thread and only notes the CC number; the message thread writes the map.

#include "CcMap.h"
#include "MidiRouter.h"

#include <atomic>

namespace reza::dsp
{

class MidiLearn
{
public:
    // ---- message thread -------------------------------------------------------------------------------------

    /** Waits for the next NoteOn for `voice`. Drops a CC learn in progress (exclusive). Out of range = cancel. */
    void armNote (int voice) noexcept
    {
        if (voice < 0 || voice >= kNumVoices)
        {
            cancel();
            return;
        }
        dropCc();
        noteVoiceIdx.store (voice, std::memory_order_release);
    }

    /** Waits for the next CC for a destination. Drops a note learn in progress (exclusive). */
    bool armCc (CcKind kind, int param) noexcept
    {
        if (! CcMap::isAssignableParam (kind, param))
            return false;
        noteVoiceIdx.store (-1, std::memory_order_release);
        captured.store (-1, std::memory_order_release);
        target.store (pack (kind, param), std::memory_order_release);
        return true;
    }

    void cancel() noexcept
    {
        noteVoiceIdx.store (-1, std::memory_order_release);
        dropCc();
    }

    /** Voice whose note is being learned, or -1. */
    int noteVoice() const noexcept { return noteVoiceIdx.load (std::memory_order_acquire); }

    /** True while a knob waits for a CC (also after the CC arrived and before takeCcCapture()). */
    bool ccArmed() const noexcept { return target.load (std::memory_order_acquire) >= 0; }

    /** Destination a CC learn waits for; false when none. */
    bool ccTarget (CcKind& kind, int& param) const noexcept
    {
        const int t = target.load (std::memory_order_acquire);
        if (t < 0)
            return false;
        unpack (t, kind, param);
        return true;
    }

    /** CC learn finished: the CC the audio thread noted and its destination; ends the learn. */
    bool takeCcCapture (int& cc, CcKind& kind, int& param) noexcept
    {
        const int c = captured.load (std::memory_order_acquire);
        if (c < 0)
            return false;
        const int t = target.load (std::memory_order_acquire);
        dropCc();
        if (t < 0)
            return false; // cancelled while the CC was in flight
        cc = c;
        unpack (t, kind, param);
        return true;
    }

    // ---- audio thread ---------------------------------------------------------------------------------------

    /**
     * A controller message. While a CC learn waits and the message passes the channel filter of the bank and is
     * assignable (not 120/121/123), the first CC is noted and true is returned: the caller must not also apply
     * it as an override. Allocates nothing, locks nothing.
     */
    bool captureCc (int cc, int midiChannel1To16, const ParamBank& bank) noexcept
    {
        if (target.load (std::memory_order_acquire) < 0 || captured.load (std::memory_order_acquire) >= 0)
            return false;
        if (! CcMap::isAssignableCc (cc) || ! MidiRouter::matchesChannel (midiChannel1To16, bank))
            return false;
        captured.store (cc, std::memory_order_release);
        return true;
    }

    /** Audio thread: the learned note was taken; ends the note learn. */
    void endNote() noexcept { noteVoiceIdx.store (-1, std::memory_order_release); }

private:
    static constexpr int pack (CcKind kind, int param) noexcept
    {
        return (kind == CcKind::Master ? 0x8000 : 0) | param;
    }

    static void unpack (int t, CcKind& kind, int& param) noexcept
    {
        kind = (t & 0x8000) != 0 ? CcKind::Master : CcKind::Voice;
        param = t & 0x7FFF;
    }

    void dropCc() noexcept
    {
        target.store (-1, std::memory_order_release);
        captured.store (-1, std::memory_order_release);
    }

    std::atomic<int> noteVoiceIdx { -1 };
    std::atomic<int> target { -1 };   // packed destination, -1 = no CC learn
    std::atomic<int> captured { -1 }; // CC noted by the audio thread, -1 = none yet
};

static_assert (std::atomic<int>::is_always_lock_free, "learn state must be lock-free (audio thread)");

} // namespace reza::dsp
