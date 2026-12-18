#pragma once

// CC -> parameter map core: up to 32 {cc, kind, param} entries, the assignment rules,
// the knob curve used to turn a CC value into a real parameter value, and the Trado Link preset.
// Pure C++17, zero JUCE dependency. The table is written by the message thread and read by the audio thread
// with relaxed atomics: resolve() allocates nothing and takes no locks.

#include "../RezaParams.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace reza::dsp
{

/** Maximum number of CC assignments. */
inline constexpr int kMaxCcMappings = 32;

/** What an entry points at: a VoiceParam of the selected voice, or a MasterParam. */
enum class CcKind : int
{
    Voice = 0,
    Master = 1
};

/** One assignment as seen by the UI and the state serializer. */
struct CcEntry
{
    int cc = 0;
    CcKind kind = CcKind::Voice;
    int param = 0; // VoiceParam or MasterParam index, according to `kind`
};

/** Result of CcMap::resolve(): the ParamBank index and the real value, already on the knob's own curve. */
struct CcResolved
{
    bool valid = false;
    int bankIndex = -1;
    float value = 0.0f;
};

/** Outcome of CcMap::assign(). */
enum class CcAssignResult : int
{
    Ok = 0,
    BadCc,     // outside 0..127, or 120/121/123 (reserved by Reza)
    BadParam,  // outside range, or not ParamKind::Float
    Full       // 32 entries already and the new one replaces none
};

/** Real value of a Float parameter at normalised position `n01`, with the same taper as the host knob. */
inline float ccKnobValue (const ParamDesc& d, bool logHz, float n01) noexcept
{
    n01 = std::clamp (n01, 0.0f, 1.0f);

    if (logHz)
    {
        // Same law as juce::NormalisableRange::setSkewForCentre (sqrt (min * max)): v = min + range * n^(1/skew),
        // so the middle of the knob is the geometric mean.
        const float range = d.maxVal - d.minVal;
        const float mid   = std::sqrt (d.minVal * d.maxVal);
        const float skew  = std::log (0.5f) / std::log ((mid - d.minVal) / range);
        const float shaped = n01 <= 0.0f ? 0.0f : std::exp (std::log (n01) / skew);
        return std::clamp (d.minVal + range * shaped, d.minVal, d.maxVal);
    }

    return std::clamp (d.minVal + (d.maxVal - d.minVal) * n01, d.minVal, d.maxVal);
}

/**
 * The CC map. Entries pack into one std::atomic<std::uint32_t> each: `cc << 16 | kind << 15 | param`, with
 * all-ones meaning "empty". Only the message thread may call the mutating functions; the audio thread only
 * calls resolve() (and the const accessors).
 *
 * Rules: one CC -> one destination and one destination <- one CC (assigning a used one drops the
 * old link); CC 120/121/123 keep their meaning and are rejected; only ParamKind::Float parameters are valid.
 */
class CcMap
{
public:
    static constexpr std::uint32_t kEmptySlot = 0xFFFFFFFFu;

    /** CC 0..127 that is not 120 (All Sound Off), 121 (Reset All Controllers) or 123 (All Notes Off). */
    static constexpr bool isAssignableCc (int cc) noexcept
    {
        return cc >= 0 && cc <= 127 && cc != 120 && cc != 121 && cc != 123;
    }

    static constexpr bool isAssignableParam (CcKind kind, int param) noexcept
    {
        if (kind == CcKind::Voice)
            return param >= 0 && param < kParamsPerVoice
                && kVoiceParamDescs[static_cast<std::size_t> (param)].kind == ParamKind::Float;
        if (kind == CcKind::Master)
            return param >= 0 && param < kMasterParams
                && kMasterParamDescs[static_cast<std::size_t> (param)].kind == ParamKind::Float;
        return false;
    }

    static constexpr bool isValid (const CcEntry& e) noexcept
    {
        return isAssignableCc (e.cc) && isAssignableParam (e.kind, e.param);
    }

    CcMap() noexcept { clear(); }

    CcMap (const CcMap&) = delete;
    CcMap& operator= (const CcMap&) = delete;

    /** Message thread. Adds or replaces an assignment; see the class rules. Leaves the map intact on failure. */
    CcAssignResult assign (int cc, CcKind kind, int param) noexcept
    {
        if (! isAssignableCc (cc))
            return CcAssignResult::BadCc;
        if (! isAssignableParam (kind, param))
            return CcAssignResult::BadParam;

        const std::uint32_t packed = pack ({ cc, kind, param });

        // Decide the destination slot before touching anything, so Full leaves the map untouched.
        int target = -1;
        for (int i = 0; i < kMaxCcMappings; ++i)
        {
            const std::uint32_t s = load (i);
            if (s != kEmptySlot && cc == ccOf (s)) { target = i; break; }
        }
        if (target < 0)
        {
            for (int i = 0; i < kMaxCcMappings && target < 0; ++i)
            {
                const std::uint32_t s = load (i);
                if (s != kEmptySlot && destOf (s) == destOf (packed))
                    target = i; // reuse the slot of the old link to this destination
            }
        }
        if (target < 0)
        {
            for (int i = 0; i < kMaxCcMappings; ++i)
                if (load (i) == kEmptySlot) { target = i; break; }
        }
        if (target < 0)
            return CcAssignResult::Full;

        // One store publishes the new link; then the old links to the same CC or destination go away.
        slots[static_cast<std::size_t> (target)].store (packed, std::memory_order_relaxed);
        for (int i = 0; i < kMaxCcMappings; ++i)
        {
            if (i == target)
                continue;
            const std::uint32_t s = load (i);
            if (s != kEmptySlot && (ccOf (s) == cc || destOf (s) == destOf (packed)))
                slots[static_cast<std::size_t> (i)].store (kEmptySlot, std::memory_order_relaxed);
        }
        return CcAssignResult::Ok;
    }

    /** Message thread. Removes the link of a CC; returns false if it had none. */
    bool removeCc (int cc) noexcept
    {
        bool removed = false;
        for (int i = 0; i < kMaxCcMappings; ++i)
        {
            const std::uint32_t s = load (i);
            if (s != kEmptySlot && ccOf (s) == cc)
            {
                slots[static_cast<std::size_t> (i)].store (kEmptySlot, std::memory_order_relaxed);
                removed = true;
            }
        }
        return removed;
    }

    /** Message thread. Removes the link to a destination; returns false if it had none. */
    bool removeParam (CcKind kind, int param) noexcept
    {
        const std::uint32_t dest = destOf (pack ({ 0, kind, param }));
        bool removed = false;
        for (int i = 0; i < kMaxCcMappings; ++i)
        {
            const std::uint32_t s = load (i);
            if (s != kEmptySlot && destOf (s) == dest)
            {
                slots[static_cast<std::size_t> (i)].store (kEmptySlot, std::memory_order_relaxed);
                removed = true;
            }
        }
        return removed;
    }

    void clear() noexcept
    {
        for (auto& s : slots)
            s.store (kEmptySlot, std::memory_order_relaxed);
    }

    int count() const noexcept
    {
        int n = 0;
        for (int i = 0; i < kMaxCcMappings; ++i)
            if (load (i) != kEmptySlot)
                ++n;
        return n;
    }

    /** CC currently linked to a destination, or -1. */
    int ccForParam (CcKind kind, int param) const noexcept
    {
        const std::uint32_t dest = destOf (pack ({ 0, kind, param }));
        for (int i = 0; i < kMaxCcMappings; ++i)
        {
            const std::uint32_t s = load (i);
            if (s != kEmptySlot && destOf (s) == dest)
                return ccOf (s);
        }
        return -1;
    }

    /** Fills `out` with the entry of a CC; false if it has none. */
    bool find (int cc, CcEntry& out) const noexcept
    {
        for (int i = 0; i < kMaxCcMappings; ++i)
        {
            const std::uint32_t s = load (i);
            if (s != kEmptySlot && ccOf (s) == cc)
            {
                out = unpack (s);
                return true;
            }
        }
        return false;
    }

    /** Fills `out` with the entry in a slot (0..31); false if the slot is empty. For tables and state. */
    bool entryAt (int slot, CcEntry& out) const noexcept
    {
        if (slot < 0 || slot >= kMaxCcMappings)
            return false;
        const std::uint32_t s = load (slot);
        if (s == kEmptySlot)
            return false;
        out = unpack (s);
        return true;
    }

    /**
     * Audio thread. CC number and 7-bit value -> ParamBank index and real value. A voice entry points at
     * `selectedVoice`. `valid` is false when the CC has no entry or the voice is out of range.
     */
    CcResolved resolve (int cc, int value7, int selectedVoice) const noexcept
    {
        CcResolved out;
        for (int i = 0; i < kMaxCcMappings; ++i)
        {
            const std::uint32_t s = load (i);
            if (s == kEmptySlot || ccOf (s) != cc)
                continue;

            const CcEntry e = unpack (s);
            int index = -1;
            bool logHz = false;
            if (e.kind == CcKind::Voice)
            {
                if (selectedVoice < 0 || selectedVoice >= kNumVoices)
                    return out;
                index = voiceParamIndex (selectedVoice, static_cast<VoiceParam> (e.param));
                logHz = isLogHzVoiceParam (e.param);
            }
            else
                index = masterParamIndex (static_cast<MasterParam> (e.param));

            if (index < 0 || index >= kTotalParams)
                return out;

            const float n01 = static_cast<float> (std::clamp (value7, 0, 127)) / 127.0f;
            out.valid = true;
            out.bankIndex = index;
            out.value = ccKnobValue (paramDescAt (index), logHz, n01);
            return out;
        }
        return out;
    }

private:
    static constexpr std::uint32_t pack (const CcEntry& e) noexcept
    {
        return (static_cast<std::uint32_t> (e.cc) << 16)
             | (static_cast<std::uint32_t> (e.kind == CcKind::Master ? 1 : 0) << 15)
             | static_cast<std::uint32_t> (e.param);
    }

    static constexpr CcEntry unpack (std::uint32_t s) noexcept
    {
        return { ccOf (s), ((s >> 15) & 1u) != 0 ? CcKind::Master : CcKind::Voice, static_cast<int> (s & 0x7FFFu) };
    }

    static constexpr int ccOf (std::uint32_t s) noexcept { return static_cast<int> (s >> 16); }
    static constexpr std::uint32_t destOf (std::uint32_t s) noexcept { return s & 0xFFFFu; } // kind + param

    std::uint32_t load (int i) const noexcept { return slots[static_cast<std::size_t> (i)].load (std::memory_order_relaxed); }

    std::array<std::atomic<std::uint32_t>, kMaxCcMappings> slots {};
};

static_assert (std::atomic<std::uint32_t>::is_always_lock_free, "CC table reads must be lock-free (audio thread)");
static_assert (kMaxCcMappings == 32, "up to 32 entries");
static_assert (kParamsPerVoice < 0x8000 && kMasterParams < 0x8000, "param index must fit in 15 bits");

/** Trado Link preset: the four default CC lanes of Trado on the selected voice. */
inline constexpr std::array<CcEntry, 4> kTradoLinkPreset {{
    { 1,  CcKind::Voice, static_cast<int> (VoiceParam::Decay)  },
    { 11, CcKind::Voice, static_cast<int> (VoiceParam::Tone)   },
    { 74, CcKind::Voice, static_cast<int> (VoiceParam::Filter) },
    { 71, CcKind::Voice, static_cast<int> (VoiceParam::Drive)  },
}};

/** Message thread. Replaces the whole map with the Trado Link preset. */
inline void applyTradoLink (CcMap& map) noexcept
{
    map.clear();
    for (const auto& e : kTradoLinkPreset)
        map.assign (e.cc, e.kind, e.param);
}

} // namespace reza::dsp
