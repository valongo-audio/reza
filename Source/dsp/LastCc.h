#pragma once

// Last CC monitor: the last controller message seen by the audio thread, assigned or not, for the
// "Last CC: 74 = 93 (ch 1)" line of Settings > MIDI CC. Pure C++17, zero JUCE dependency.
//
// One packed std::atomic<std::uint32_t>: the audio thread (single writer) stores, the editor timer loads. No
// allocation, no lock. A rolling 7-bit sequence number changes with every message so the UI can tell a repeated
// identical CC from no CC at all.

#include <atomic>
#include <cstdint>

namespace reza::dsp
{

struct LastCcSnapshot
{
    bool valid = false;     // false until the first CC arrives
    int cc = 0;             // 0..127
    int value = 0;          // 0..127
    int channel = 1;        // 1..16
    std::uint32_t seq = 0;  // 0..127, rolls over; differs from the previous message
};

class LastCc
{
public:
    /** Audio thread (the only writer). Out-of-range inputs are clamped. */
    void note (int cc, int value, int channel1To16) noexcept
    {
        const std::uint32_t prev = packed.load (std::memory_order_relaxed);
        const std::uint32_t seq = (((prev >> kSeqShift) & 0x7Fu) + 1u) & 0x7Fu;
        packed.store (kValidBit
                          | (seq << kSeqShift)
                          | (static_cast<std::uint32_t> (clamp (cc, 0, 127)) << kCcShift)
                          | (static_cast<std::uint32_t> (clamp (value, 0, 127)) << kValueShift)
                          | static_cast<std::uint32_t> (clamp (channel1To16, 1, 16)),
                      std::memory_order_release);
    }

    /** Any thread. */
    LastCcSnapshot read() const noexcept
    {
        const std::uint32_t p = packed.load (std::memory_order_acquire);
        LastCcSnapshot s;
        s.valid = (p & kValidBit) != 0u;
        s.seq = (p >> kSeqShift) & 0x7Fu;
        s.cc = static_cast<int> ((p >> kCcShift) & 0x7Fu);
        s.value = static_cast<int> ((p >> kValueShift) & 0x7Fu);
        s.channel = static_cast<int> (p & 0x1Fu);
        return s;
    }

    /** Message thread. Forgets the last message (kit/state loads do not call this: it is a monitor, not state). */
    void reset() noexcept { packed.store (0u, std::memory_order_release); }

private:
    static constexpr std::uint32_t kValidBit = 0x80000000u;
    // Layout: bit 31 valid | bits 24..30 seq (7 bits) | bits 16..22 cc | bits 8..14 value | bits 0..4 channel
    static constexpr int kSeqShift = 24;
    static constexpr int kCcShift = 16;
    static constexpr int kValueShift = 8;
    static constexpr int clamp (int v, int lo, int hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }

    std::atomic<std::uint32_t> packed { 0u };
};

static_assert (std::atomic<std::uint32_t>::is_always_lock_free, "last CC monitor must be lock-free (audio thread)");

} // namespace reza::dsp
