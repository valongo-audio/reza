#include "check.h"
#include "dsp/SampleLayer.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

// SL.2: LockFreeSampleSlot must never free a node the audio thread is about to read.
// The reader loads the current node and only then bumps its reader count; a publish()
// landing in that gap used to see zero readers and delete the node (use-after-free).
// This stress test is meant to run under AddressSanitizer, where that shows up as a crash.

namespace
{

std::shared_ptr<const reza::dsp::SampleBuffer> makeBuffer (float value)
{
    auto buf = std::make_shared<reza::dsp::SampleBuffer>();
    buf->samples.assign (64, value);
    return buf;
}

} // namespace

TEST (sample_slot_publish_never_frees_a_node_being_acquired)
{
    using reza::dsp::LockFreeSampleSlot;

    LockFreeSampleSlot slot;
    slot.publish (makeBuffer (1.0f));

    std::atomic<bool> stop { false };
    std::atomic<long> reads { 0 };
    std::atomic<long> badValues { 0 };

    std::thread reader ([&]
    {
        while (! stop.load (std::memory_order_relaxed))
        {
            LockFreeSampleSlot::HeldNode* node = nullptr;
            if (const auto* buf = slot.acquireReader (node))
            {
                // Every published buffer is filled with a positive constant.
                if (buf->samples.empty() || ! (buf->samples.front() > 0.0f) || buf->samples.back() != buf->samples.front())
                    badValues.fetch_add (1, std::memory_order_relaxed);
                reads.fetch_add (1, std::memory_order_relaxed);
            }
            LockFreeSampleSlot::releaseReader (node);
        }
    });

    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds (1500);
    long publishes = 0;
    while (std::chrono::steady_clock::now() < until)
    {
        slot.publish (makeBuffer (1.0f + static_cast<float> (publishes % 7)));
        ++publishes;
    }

    stop.store (true);
    reader.join();

    CHECK (publishes > 1000);
    CHECK (reads.load() > 1000);
    CHECK (badValues.load() == 0);
}

TEST (sample_slot_clear_and_republish_keeps_reading_safe)
{
    using reza::dsp::LockFreeSampleSlot;

    LockFreeSampleSlot slot;
    LockFreeSampleSlot::HeldNode* held = nullptr;
    CHECK (slot.acquireReader (held) == nullptr);
    LockFreeSampleSlot::releaseReader (held);

    slot.publish (makeBuffer (2.0f));
    const auto* buf = slot.acquireReader (held);
    CHECK (buf != nullptr);

    // A reader holding the old node across a publish keeps a valid buffer until it releases.
    slot.publish (nullptr);
    CHECK (buf->samples.front() == 2.0f);
    LockFreeSampleSlot::releaseReader (held);

    LockFreeSampleSlot::HeldNode* after = nullptr;
    CHECK (slot.acquireReader (after) == nullptr);
    LockFreeSampleSlot::releaseReader (after);
}
