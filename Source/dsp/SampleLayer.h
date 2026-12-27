#pragma once

// Lock-free Synth + Sample Layer engine, immutable sample buffer, and WAV/AIFF decoder/resampler for Reza.
// Pure C++17, zero JUCE dependency, zero allocations and zero locks on the audio thread.

#include "DspPrimitives.h"
#include "VoiceBase.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace reza::dsp
{

/** Maximum supported one-shot sample duration (10 seconds at 96 kHz = 960,000 mono frames). */
inline constexpr std::size_t kMaxSampleFrames = 960000u;

/** Immutable decoded mono sample buffer published from non-audio thread to audio thread. */
struct SampleBuffer
{
    std::vector<float> samples; // Mono normalized waveform (allocated once on background/message thread, never mutated)
    double sampleRate = 48000.0;
    std::string filePath;

    bool isEmpty() const noexcept { return samples.empty(); }
    int numFrames() const noexcept { return static_cast<int> (samples.size()); }
};

/** Per-voice control snapshot for the parallel Sample Layer. */
struct SampleLayerControl
{
    float mix01       = 0.0f;  // 0 = 100% synth, 0.5 = 50/50 hybrid, 1 = 100% sample one-shot
    float pitchSt     = 0.0f;  // -24 .. +24 semitones (plus global tune / chromatic offset, clamped to +/-36 st)
    float start01     = 0.0f;  // 0 .. 0.90 normalized start offset into buffer
    float decay01     = 0.8f;  // 0 .. 1 envelope decay scaling
    float filterPct   = 0.0f;  // -100 .. +100% bipolar DJ filter (< 0 LPF, 0 exact bypass, > 0 HPF)
    bool  reverse     = false; // Reverse playback (zero allocs, zero buffer copy)
    bool  phaseInvert = false; // Polarity inversion (phase alignment with synthesized voice)
};

/**
 * Lock-free atomic pointer publication slot for one voice's SampleBuffer.
 * - Audio thread calls acquireReader() / releaseReader() using a single atomic fetch_add / fetch_sub (0 locks, 0 allocs).
 * - Non-audio thread calls publish() and garbage-collects retired buffers whose activeReaders count is 0.
 * - SL.2: a reader announces itself in readersInFlight before loading the node and leaves after bumping
 *   the node's activeReaders, so a node retired by publish() is only freed when no reader can still be
 *   between that load and that increment (otherwise the audio thread could touch freed memory).
 */
class LockFreeSampleSlot
{
public:
    LockFreeSampleSlot() noexcept = default;

    ~LockFreeSampleSlot()
    {
        auto* cur = currentSlot.exchange (nullptr, std::memory_order_acq_rel);
        delete cur;
        for (auto* r : retiredList)
            delete r;
    }

    LockFreeSampleSlot (const LockFreeSampleSlot&) = delete;
    LockFreeSampleSlot& operator= (const LockFreeSampleSlot&) = delete;

    struct HeldNode
    {
        std::shared_ptr<const SampleBuffer> buffer;
        std::atomic<int> activeReaders { 0 };
        bool retired = false;
    };

    /** Audio-thread safe: acquires immutable sample buffer pointer with zero allocations and zero locks. */
    const SampleBuffer* acquireReader (HeldNode*& outNode) const noexcept
    {
        // seq_cst on readersInFlight, currentSlot and activeReaders: publish() must either see this reader
        // in flight or see its activeReaders increment (see canFree()).
        readersInFlight.fetch_add (1, std::memory_order_seq_cst);
        HeldNode* node = currentSlot.load (std::memory_order_seq_cst);
        if (node != nullptr)
            node->activeReaders.fetch_add (1, std::memory_order_seq_cst);
        readersInFlight.fetch_sub (1, std::memory_order_seq_cst);

        outNode = node;
        return node != nullptr ? node->buffer.get() : nullptr;
    }

    /** Audio-thread safe: releases reader reference acquired by acquireReader(). */
    static void releaseReader (HeldNode* node) noexcept
    {
        if (node != nullptr)
            node->activeReaders.fetch_sub (1, std::memory_order_release);
    }

    /** Non-audio thread ONLY: publishes a new immutable SampleBuffer (or nullptr to clear) and reclaims retired nodes. */
    void publish (std::shared_ptr<const SampleBuffer> newBuf)
    {
        collectGarbage();

        HeldNode* newNode = nullptr;
        if (newBuf != nullptr && ! newBuf->isEmpty())
        {
            newNode = new HeldNode();
            newNode->buffer = std::move (newBuf);
        }

        HeldNode* oldNode = currentSlot.exchange (newNode, std::memory_order_seq_cst);
        if (oldNode != nullptr)
        {
            oldNode->retired = true;
            if (canFree (oldNode))
                delete oldNode;
            else
                retiredList.push_back (oldNode);
        }
    }

    /** Non-audio thread ONLY: returns a shared_ptr to the currently published SampleBuffer (for UI waveform preview / state). */
    std::shared_ptr<const SampleBuffer> getCurrentBufferNonRealtime() const noexcept
    {
        HeldNode* node = currentSlot.load (std::memory_order_acquire);
        return node != nullptr ? node->buffer : nullptr;
    }

    void collectGarbage()
    {
        retiredList.erase (
            std::remove_if (retiredList.begin(), retiredList.end(), [this] (HeldNode* n)
            {
                if (canFree (n))
                {
                    delete n;
                    return true;
                }
                return false;
            }),
            retiredList.end());
    }

private:
    // A retired node (no longer in currentSlot) can be freed once no reader is between loading
    // currentSlot and bumping activeReaders, and no reader holds it. New readers cannot reach it.
    bool canFree (const HeldNode* n) const noexcept
    {
        return readersInFlight.load (std::memory_order_seq_cst) == 0
            && n->activeReaders.load (std::memory_order_seq_cst) <= 0;
    }

    std::atomic<HeldNode*> currentSlot { nullptr };
    mutable std::atomic<int> readersInFlight { 0 };
    std::vector<HeldNode*> retiredList; // Touched ONLY on non-audio thread
};

static_assert (std::atomic<LockFreeSampleSlot::HeldNode*>::is_always_lock_free,
               "atomic<HeldNode*> must be lock-free");

/**
 * Polyphonic/monophonic real-time sample player with 3 sub-slots (matching VoicePool),
 * 4-point Hermite cubic interpolation, pitch shifting (+/-24 st), start offset, decay envelope,
 * and smooth 2-3 ms voice-steal / choke fade-out.
 */
class SampleVoicePool
{
public:
    static constexpr int kNumSlots = 3;

    void prepare (double sr) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        for (auto& s : subVoices)
            s.env.prepare (sampleRate);
        sampleFilter.prepare (sampleRate);
        filterSmooth.prepare (sampleRate, 5.0f);
        phaseSignSmooth.prepare (sampleRate, 2.0f);
        bendCoeff = BendGlide::coeffFor (sampleRate);
        reset();
    }

    void reset() noexcept
    {
        for (auto& s : subVoices)
        {
            s.active = false;
            s.readPos = 0.0;
            s.endFrame = 0;
            s.reverse = false;
            s.velGain = 0.0f;
            s.fadeGain = 1.0f;
            s.fadeStep = 0.0f;
            s.fading = false;
            s.pitchOffsetSt = 0.0f;
            s.bend.snap (0.0f);
            s.hitOrder = 0u;
            s.env.reset();
        }
        sampleFilter.reset();
        filterSmooth.snap (0.0f);
        phaseSignSmooth.snap (1.0f);
        lastFilterNorm = 2.0f;
        filterInitialized = false;
        hitCounter = 0u;
        bendFollower = -1;
    }

    /** True while any sub-voice still plays (or fades). */
    bool anyActive() const noexcept
    {
        for (const auto& s : subVoices)
            if (s.active)
                return true;
        return false;
    }

    /** A new hit on the slot: the sub-voices already sounding hold the bend they have. */
    void freezeBend() noexcept { bendFollower = -1; }

    void trigger (float vel01,
                  const SampleLayerControl& ctrl,
                  const SampleBuffer* buf,
                  bool monoCrossfade,
                  float monoFadeSamples,
                  float stealFadeSamples,
                  float hitPitchOffsetSt = 0.0f,
                  float bendTargetSt = 0.0f) noexcept
    {
        if (buf == nullptr || buf->isEmpty() || ctrl.mix01 <= 1.0e-4f)
            return;

        int chosen = -1;
        for (int i = 0; i < kNumSlots; ++i)
        {
            if (! subVoices[static_cast<std::size_t> (i)].active)
            {
                chosen = i;
                break;
            }
        }

        if (chosen < 0)
        {
            int best = 0;
            for (int i = 1; i < kNumSlots; ++i)
            {
                const auto& b = subVoices[static_cast<std::size_t> (best)];
                const auto& c = subVoices[static_cast<std::size_t> (i)];
                if (c.fading && ! b.fading)
                    best = i;
                else if (c.fading == b.fading && c.hitOrder < b.hitOrder)
                    best = i;
            }
            chosen = best;
        }

        if (monoCrossfade)
        {
            for (int i = 0; i < kNumSlots; ++i)
            {
                if (i != chosen && subVoices[static_cast<std::size_t> (i)].active)
                    startFadeOut (i, monoFadeSamples);
            }
        }
        else
        {
            int oldestActive = -1;
            int nonFadingCount = 0;
            for (int i = 0; i < kNumSlots; ++i)
            {
                const auto& sv = subVoices[static_cast<std::size_t> (i)];
                if (i != chosen && sv.active && ! sv.fading)
                {
                    ++nonFadingCount;
                    if (oldestActive < 0 || sv.hitOrder < subVoices[static_cast<std::size_t> (oldestActive)].hitOrder)
                        oldestActive = i;
                }
            }
            if (nonFadingCount >= 2 && oldestActive >= 0)
                startFadeOut (oldestActive, stealFadeSamples);
        }

        const int totalFrames = buf->numFrames();
        const float startClamped = clampf (ctrl.start01, 0.0f, 0.92f);
        const int startOffset = std::clamp (static_cast<int> (std::lround (startClamped * static_cast<float> (totalFrames - 1))),
                                            0, std::max (0, totalFrames - 2));

        auto& sv = subVoices[static_cast<std::size_t> (chosen)];
        sv.active   = true;
        sv.reverse  = ctrl.reverse;
        if (ctrl.reverse)
        {
            const int revStart = std::clamp ((totalFrames - 1) - startOffset, 1, std::max (1, totalFrames - 1));
            sv.readPos = static_cast<double> (revStart);
        }
        else
        {
            sv.readPos = static_cast<double> (startOffset);
        }
        sv.endFrame = totalFrames;
        sv.velGain  = velocityGain (vel01);
        sv.fadeGain = 1.0f;
        sv.fadeStep = 0.0f;
        sv.fading   = false;
        sv.pitchOffsetSt = hitPitchOffsetSt;
        sv.bend.snap (bendTargetSt);
        bendFollower = chosen;
        sv.hitOrder = ++hitCounter;

        if (! filterInitialized)
        {
            filterSmooth.snap (clampf (ctrl.filterPct * 0.01f, -1.0f, 1.0f));
            phaseSignSmooth.snap (ctrl.phaseInvert ? -1.0f : 1.0f);
            filterInitialized = true;
        }

        const float decMs = expRange (clampf (ctrl.decay01, 0.0f, 1.0f), 25.0f, 4500.0f);
        sv.env.trigger (0.35f, decMs);
    }

    void chokeAll (float fadeSamples) noexcept
    {
        for (int i = 0; i < kNumSlots; ++i)
        {
            if (subVoices[static_cast<std::size_t> (i)].active)
                startFadeOut (i, fadeSamples);
        }
    }

    float process (const SampleLayerControl& ctrl, const SampleBuffer* buf, float bendTargetSt = 0.0f) noexcept
    {
        if (buf == nullptr || buf->isEmpty() || ctrl.mix01 <= 1.0e-4f)
            return 0.0f;

        const float targetFilter = clampf (ctrl.filterPct * 0.01f, -1.0f, 1.0f);
        const float targetSign   = ctrl.phaseInvert ? -1.0f : 1.0f;
        if (! filterInitialized)
        {
            filterSmooth.snap (targetFilter);
            phaseSignSmooth.snap (targetSign);
            filterInitialized = true;
        }
        else
        {
            filterSmooth.setTarget (targetFilter);
            phaseSignSmooth.setTarget (targetSign);
        }

        const float decMs = expRange (clampf (ctrl.decay01, 0.0f, 1.0f), 25.0f, 4500.0f);
        const double rateRatio  = (buf->sampleRate > 1000.0 ? buf->sampleRate : sampleRate) / sampleRate;

        const float* data = buf->samples.data();
        const int nFrames = buf->numFrames();

        float sum = 0.0f;
        for (int i = 0; i < kNumSlots; ++i)
        {
            auto& sv = subVoices[static_cast<std::size_t> (i)];
            if (! sv.active)
                continue;

            if (i == bendFollower)
                sv.bend.step (bendTargetSt, bendCoeff);

            const float offsetSt = sv.pitchOffsetSt + sv.bend.value();
            const double pitchRatio = static_cast<double> (semitonesToRatio (clampf (ctrl.pitchSt + offsetSt, -36.0f, 36.0f)));
            const double step       = pitchRatio * rateRatio;

            sv.env.setDecayMs (decMs);
            const float envVal = sv.env.next();
            const bool outOfBounds = sv.reverse
                ? (sv.readPos <= 0.0)
                : (sv.readPos >= static_cast<double> (nFrames - 1));
            if (! sv.env.isActive() || outOfBounds)
            {
                sv.active = false;
                sv.fading = false;
                continue;
            }

            float s = sampleHermite (data, nFrames, sv.readPos) * envVal * sv.velGain;
            if (sv.reverse)
            {
                sv.readPos -= step;
                // Gentle 64-sample anti-click taper approaching frame 0
                if (sv.readPos < 64.0)
                    s *= static_cast<float> (std::max (0.0, sv.readPos / 64.0));
            }
            else
            {
                sv.readPos += step;
                // Gentle end-of-buffer 64-sample anti-click taper
                const double rem = static_cast<double> (nFrames - 1) - sv.readPos;
                if (rem < 64.0)
                    s *= static_cast<float> (std::max (0.0, rem / 64.0));
            }

            if (sv.fading)
            {
                s *= sv.fadeGain;
                sv.fadeGain -= sv.fadeStep;
                if (sv.fadeGain <= 0.0f)
                {
                    sv.fadeGain = 0.0f;
                    sv.fadeStep = 0.0f;
                    sv.fading = false;
                    sv.active = false;
                }
            }

            sum += s;
        }

        // Smoothed polarity inversion (Phase Ø) for click-free live phase alignment
        sum *= phaseSignSmooth.next();

        // Dedicated bipolar DJ filter for Sample Layer (< 0 LPF, 0 exact bypass, > 0 HPF)
        const float f = filterSmooth.next();
        const float af = std::fabs (f);
        if (af > 1.0e-5f)
        {
            if (std::fabs (f - lastFilterNorm) > 1.0e-5f)
            {
                const float fc = (f < 0.0f)
                    ? expRange (1.0f + f, 120.0f, 18000.0f)
                    : expRange (f, 20.0f, 4500.0f);
                sampleFilter.setParams (fc, 0.78f);
                lastFilterNorm = f;
            }
            const auto svfOut = sampleFilter.process (sum);
            const float filtered = (f < 0.0f) ? svfOut.lp : svfOut.hp;
            const float wet = (af < 0.03f) ? (af / 0.03f) : 1.0f;
            sum = sum * (1.0f - wet) + filtered * wet;
        }

        return sanitize (sum);
    }

private:
    struct SubVoice
    {
        bool active = false;
        double readPos = 0.0;
        int endFrame = 0;
        bool reverse = false;
        float velGain = 0.0f;
        float fadeGain = 1.0f;
        float fadeStep = 0.0f;
        bool fading = false;
        float pitchOffsetSt = 0.0f;
        BendGlide bend;
        std::uint32_t hitOrder = 0u;
        ExpEnv env;
    };

    static float sampleHermite (const float* data, int nFrames, double pos) noexcept
    {
        const int i1 = static_cast<int> (pos);
        const float frac = static_cast<float> (pos - static_cast<double> (i1));
        const int i0 = std::max (0, i1 - 1);
        const int i2 = std::min (nFrames - 1, i1 + 1);
        const int i3 = std::min (nFrames - 1, i1 + 2);

        const float y0 = data[i0];
        const float y1 = data[std::clamp (i1, 0, nFrames - 1)];
        const float y2 = data[i2];
        const float y3 = data[i3];

        const float c0 = y1;
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * frac + c2) * frac + c1) * frac + c0;
    }

    void startFadeOut (int idxInt, float fadeSamples) noexcept
    {
        auto& sv = subVoices[static_cast<std::size_t> (idxInt)];
        const float samples = std::max (1.0f, fadeSamples);
        const float step = sv.fadeGain / samples;
        if (! sv.fading || step > sv.fadeStep)
            sv.fadeStep = step;
        sv.fading = true;
    }

    double sampleRate = 44100.0;
    std::array<SubVoice, kNumSlots> subVoices {};
    SvfFilter sampleFilter;
    SmoothParam filterSmooth;
    SmoothParam phaseSignSmooth;
    float lastFilterNorm = 2.0f;
    bool filterInitialized = false;
    std::uint32_t hitCounter = 0u;
    int bendFollower = -1;
    double bendCoeff = 0.0045; // recomputed in prepare
};

// ============================================================================
// Pure C++17 WAV / AIFF Decoder & Resampler (Non-audio thread ONLY)
// ============================================================================

namespace detail
{
inline std::uint16_t readLe16 (const std::uint8_t* p) noexcept
{
    return static_cast<std::uint16_t> (p[0] | (static_cast<std::uint16_t> (p[1]) << 8));
}

inline std::uint32_t readLe32 (const std::uint8_t* p) noexcept
{
    return static_cast<std::uint32_t> (p[0])
         | (static_cast<std::uint32_t> (p[1]) << 8)
         | (static_cast<std::uint32_t> (p[2]) << 16)
         | (static_cast<std::uint32_t> (p[3]) << 24);
}

inline std::uint16_t readBe16 (const std::uint8_t* p) noexcept
{
    return static_cast<std::uint16_t> ((static_cast<std::uint16_t> (p[0]) << 8) | p[1]);
}

inline std::uint32_t readBe32 (const std::uint8_t* p) noexcept
{
    return (static_cast<std::uint32_t> (p[0]) << 24)
         | (static_cast<std::uint32_t> (p[1]) << 16)
         | (static_cast<std::uint32_t> (p[2]) << 8)
         | static_cast<std::uint32_t> (p[3]);
}

/** Parses 80-bit IEEE 754 extended float used in AIFF COMM chunk sample rate. */
inline double readBeExtended80 (const std::uint8_t* bytes) noexcept
{
    const int sign = (bytes[0] & 0x80) ? -1 : 1;
    int exp = ((bytes[0] & 0x7F) << 8) | bytes[1];
    std::uint64_t mant = 0;
    for (int i = 0; i < 8; ++i)
        mant = (mant << 8) | bytes[2 + i];

    if (exp == 0 && mant == 0)
        return 0.0;
    if (exp == 0x7FFF)
        return 44100.0;

    const double f = static_cast<double> (mant) / 9223372036854775808.0; // 2^63
    return sign * std::ldexp (f, exp - 16383);
}

inline std::vector<float> resampleBufferHermite (const std::vector<float>& src,
                                                 double srcRate,
                                                 double dstRate)
{
    if (src.empty() || srcRate <= 1000.0 || dstRate <= 1000.0 || std::fabs (srcRate - dstRate) < 1.0)
        return src;

    const double ratio = srcRate / dstRate;
    const std::size_t outLen = std::min (kMaxSampleFrames,
                                         static_cast<std::size_t> (std::max (1.0, std::floor (static_cast<double> (src.size()) / ratio))));
    std::vector<float> dst (outLen, 0.0f);
    const int nSrc = static_cast<int> (src.size());

    for (std::size_t i = 0; i < outLen; ++i)
    {
        const double pos = static_cast<double> (i) * ratio;
        const int i1 = static_cast<int> (pos);
        const float frac = static_cast<float> (pos - static_cast<double> (i1));
        const int i0 = std::max (0, i1 - 1);
        const int i2 = std::min (nSrc - 1, i1 + 1);
        const int i3 = std::min (nSrc - 1, i1 + 2);

        const float y0 = src[static_cast<std::size_t> (i0)];
        const float y1 = src[static_cast<std::size_t> (std::clamp (i1, 0, nSrc - 1))];
        const float y2 = src[static_cast<std::size_t> (i2)];
        const float y3 = src[static_cast<std::size_t> (i3)];

        const float c0 = y1;
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        dst[i] = sanitize (((c3 * frac + c2) * frac + c1) * frac + c0);
    }
    return dst;
}

inline bool decodeWavBytes (const std::vector<std::uint8_t>& bytes,
                            std::vector<float>& outMono,
                            double& outSampleRate)
{
    if (bytes.size() < 44 || std::memcmp (bytes.data(), "RIFF", 4) != 0 || std::memcmp (bytes.data() + 8, "WAVE", 4) != 0)
        return false;

    std::uint16_t audioFormat = 0;
    std::uint16_t numChannels = 0;
    std::uint32_t sampleRate = 0;
    std::uint16_t bitsPerSample = 0;
    const std::uint8_t* dataPtr = nullptr;
    std::uint32_t dataSize = 0;

    std::size_t pos = 12;
    while (pos + 8 <= bytes.size())
    {
        const std::uint8_t* hdr = bytes.data() + pos;
        const std::uint32_t chunkSize = readLe32 (hdr + 4);
        const std::size_t bodyOffset = pos + 8;
        if (bodyOffset + chunkSize > bytes.size())
            break;

        if (std::memcmp (hdr, "fmt ", 4) == 0 && chunkSize >= 16)
        {
            audioFormat   = readLe16 (bytes.data() + bodyOffset);
            numChannels   = readLe16 (bytes.data() + bodyOffset + 2);
            sampleRate    = readLe32 (bytes.data() + bodyOffset + 4);
            bitsPerSample = readLe16 (bytes.data() + bodyOffset + 14);
            if (audioFormat == 0xFFFEu && chunkSize >= 40) // WAVE_FORMAT_EXTENSIBLE
                audioFormat = readLe16 (bytes.data() + bodyOffset + 24);
        }
        else if (std::memcmp (hdr, "data", 4) == 0)
        {
            dataPtr  = bytes.data() + bodyOffset;
            dataSize = chunkSize;
        }

        pos = bodyOffset + chunkSize + (chunkSize & 1u);
    }

    if (dataPtr == nullptr || dataSize == 0 || numChannels == 0 || numChannels > 8 || sampleRate < 4000 || sampleRate > 384000)
        return false;

    const std::size_t bytesPerSample = bitsPerSample / 8u;
    const std::size_t frameStride = bytesPerSample * numChannels;
    if (bytesPerSample == 0 || frameStride == 0)
        return false;

    const std::size_t numFrames = std::min (kMaxSampleFrames, static_cast<std::size_t> (dataSize) / frameStride);
    if (numFrames == 0)
        return false;

    outMono.assign (numFrames, 0.0f);
    outSampleRate = static_cast<double> (sampleRate);

    for (std::size_t f = 0; f < numFrames; ++f)
    {
        float sum = 0.0f;
        for (std::uint16_t ch = 0; ch < numChannels; ++ch)
        {
            const std::uint8_t* sp = dataPtr + f * frameStride + ch * bytesPerSample;
            float s = 0.0f;
            if (audioFormat == 1u) // PCM
            {
                if (bitsPerSample == 8)
                {
                    s = static_cast<float> (static_cast<int> (sp[0]) - 128) * (1.0f / 128.0f);
                }
                else if (bitsPerSample == 16)
                {
                    const auto v = static_cast<std::int16_t> (readLe16 (sp));
                    s = static_cast<float> (v) * (1.0f / 32768.0f);
                }
                else if (bitsPerSample == 24)
                {
                    std::int32_t v = static_cast<std::int32_t> (sp[0])
                                   | (static_cast<std::int32_t> (sp[1]) << 8)
                                   | (static_cast<std::int32_t> (sp[2]) << 16);
                    if (v & 0x800000)
                        v |= ~0xFFFFFF;
                    s = static_cast<float> (v) * (1.0f / 8388608.0f);
                }
                else if (bitsPerSample == 32)
                {
                    const auto v = static_cast<std::int32_t> (readLe32 (sp));
                    s = static_cast<float> (static_cast<double> (v) / 2147483648.0);
                }
                else
                {
                    return false;
                }
            }
            else if (audioFormat == 3u && bitsPerSample == 32) // IEEE Float
            {
                float fv = 0.0f;
                std::memcpy (&fv, sp, sizeof (float));
                s = sanitize (fv);
            }
            else
            {
                return false;
            }
            sum += s;
        }
        outMono[f] = clampf (sanitize (sum / static_cast<float> (numChannels)), -1.5f, 1.5f);
    }

    return true;
}

inline bool decodeAiffBytes (const std::vector<std::uint8_t>& bytes,
                             std::vector<float>& outMono,
                             double& outSampleRate)
{
    if (bytes.size() < 46 || std::memcmp (bytes.data(), "FORM", 4) != 0
        || (std::memcmp (bytes.data() + 8, "AIFF", 4) != 0 && std::memcmp (bytes.data() + 8, "AIFC", 4) != 0))
        return false;

    std::uint16_t numChannels = 0;
    std::uint32_t numSampleFrames = 0;
    std::uint16_t sampleSizeBits = 0;
    double sampleRate = 0.0;
    bool littleEndianPcm = false;

    const std::uint8_t* ssndData = nullptr;
    std::uint32_t ssndBytes = 0;

    std::size_t pos = 12;
    while (pos + 8 <= bytes.size())
    {
        const std::uint8_t* hdr = bytes.data() + pos;
        const std::uint32_t chunkSize = readBe32 (hdr + 4);
        const std::size_t bodyOffset = pos + 8;
        if (bodyOffset + chunkSize > bytes.size())
            break;

        if (std::memcmp (hdr, "COMM", 4) == 0 && chunkSize >= 18)
        {
            numChannels     = readBe16 (bytes.data() + bodyOffset);
            numSampleFrames = readBe32 (bytes.data() + bodyOffset + 2);
            sampleSizeBits  = readBe16 (bytes.data() + bodyOffset + 6);
            sampleRate      = readBeExtended80 (bytes.data() + bodyOffset + 8);
            if (chunkSize >= 22)
            {
                const std::uint8_t* comp = bytes.data() + bodyOffset + 18;
                if (std::memcmp (comp, "sowt", 4) == 0)
                    littleEndianPcm = true;
                else if (std::memcmp (comp, "NONE", 4) != 0)
                    return false;
            }
        }
        else if (std::memcmp (hdr, "SSND", 4) == 0 && chunkSize >= 8)
        {
            const std::uint32_t offset = readBe32 (bytes.data() + bodyOffset);
            if (8u + offset < chunkSize)
            {
                ssndData  = bytes.data() + bodyOffset + 8u + offset;
                ssndBytes = chunkSize - 8u - offset;
            }
        }

        pos = bodyOffset + chunkSize + (chunkSize & 1u);
    }

    if (ssndData == nullptr || ssndBytes == 0 || numChannels == 0 || numChannels > 8
        || sampleRate < 4000.0 || sampleRate > 384000.0)
        return false;

    const std::size_t bytesPerSample = (sampleSizeBits + 7u) / 8u;
    const std::size_t frameStride = bytesPerSample * numChannels;
    if (bytesPerSample == 0 || frameStride == 0)
        return false;

    const std::size_t availFrames = static_cast<std::size_t> (ssndBytes) / frameStride;
    const std::size_t numFrames = std::min ({ kMaxSampleFrames, availFrames, static_cast<std::size_t> (numSampleFrames) });
    if (numFrames == 0)
        return false;

    outMono.assign (numFrames, 0.0f);
    outSampleRate = sampleRate;

    for (std::size_t f = 0; f < numFrames; ++f)
    {
        float sum = 0.0f;
        for (std::uint16_t ch = 0; ch < numChannels; ++ch)
        {
            const std::uint8_t* sp = ssndData + f * frameStride + ch * bytesPerSample;
            float s = 0.0f;
            if (bytesPerSample == 1)
            {
                s = static_cast<float> (static_cast<std::int8_t> (sp[0])) * (1.0f / 128.0f);
            }
            else if (bytesPerSample == 2)
            {
                const auto v = static_cast<std::int16_t> (littleEndianPcm ? readLe16 (sp) : readBe16 (sp));
                s = static_cast<float> (v) * (1.0f / 32768.0f);
            }
            else if (bytesPerSample == 3)
            {
                std::int32_t v = littleEndianPcm
                    ? (static_cast<std::int32_t> (sp[0]) | (static_cast<std::int32_t> (sp[1]) << 8) | (static_cast<std::int32_t> (sp[2]) << 16))
                    : ((static_cast<std::int32_t> (sp[0]) << 16) | (static_cast<std::int32_t> (sp[1]) << 8) | static_cast<std::int32_t> (sp[2]));
                if (v & 0x800000)
                    v |= ~0xFFFFFF;
                s = static_cast<float> (v) * (1.0f / 8388608.0f);
            }
            else if (bytesPerSample == 4)
            {
                const auto v = static_cast<std::int32_t> (littleEndianPcm ? readLe32 (sp) : readBe32 (sp));
                s = static_cast<float> (static_cast<double> (v) / 2147483648.0);
            }
            else
            {
                return false;
            }
            sum += s;
        }
        outMono[f] = clampf (sanitize (sum / static_cast<float> (numChannels)), -1.5f, 1.5f);
    }

    return true;
}
} // namespace detail

/**
 * Loads, decodes, and optionally resamples a WAV or AIFF audio file from disk (Non-audio thread ONLY).
 * Returns nullptr safely (without throwing or crashing) if the file does not exist or is invalid.
 */
inline std::shared_ptr<const SampleBuffer> loadSampleFileFromDisk (const std::string& path,
                                                                   double targetSampleRate = 0.0)
{
    if (path.empty())
        return nullptr;

    std::vector<std::uint8_t> bytes;
    {
        std::ifstream f (std::filesystem::u8path (path), std::ios::binary | std::ios::ate); // the path is UTF-8
        if (! f.is_open())
            return nullptr;

        const auto fileSize = f.tellg();
        if (fileSize <= 44 || fileSize > static_cast<std::streamoff> (64 * 1024 * 1024)) // cap at 64 MB
            return nullptr;

        bytes.resize (static_cast<std::size_t> (fileSize));
        f.seekg (0, std::ios::beg);
        if (! f.read (reinterpret_cast<char*> (bytes.data()), fileSize))
            return nullptr;
    }

    std::vector<float> mono;
    double srcRate = 48000.0;
    const bool ok = detail::decodeWavBytes (bytes, mono, srcRate)
                 || detail::decodeAiffBytes (bytes, mono, srcRate);
    if (! ok || mono.empty())
        return nullptr;

    auto buf = std::make_shared<SampleBuffer>();
    buf->filePath = path;
    if (targetSampleRate > 1000.0 && std::fabs (targetSampleRate - srcRate) >= 1.0)
    {
        buf->samples = detail::resampleBufferHermite (mono, srcRate, targetSampleRate);
        buf->sampleRate = targetSampleRate;
    }
    else
    {
        buf->samples = std::move (mono);
        buf->sampleRate = srcRate;
    }
    return buf;
}

} // namespace reza::dsp

namespace reza
{
/** Short label for the sample file button: the placeholder when empty, otherwise the file name. */
inline std::string formatSampleBadgeLabel (const std::string& path)
{
    if (path.empty())
        return "Load WAV / AIFF...";

    const auto slashPos = path.find_last_of ("/\\");
    return (slashPos == std::string::npos) ? path : path.substr (slashPos + 1);
}
} // namespace reza

namespace reza::sample_drop
{
/** Integer rectangle of a pad card, in the same coordinates as the point passed to padSlotAt. */
struct PadRect
{
    int x = 0, y = 0, w = 0, h = 0;
};

/** SL.3: slot (index into `rects`) of the first visible pad containing (x, y), or -1 if none. */
inline int padSlotAt (const PadRect* rects, const bool* visible, int count, int x, int y) noexcept
{
    for (int i = 0; i < count; ++i)
        if (visible[i] && x >= rects[i].x && y >= rects[i].y
            && x < rects[i].x + rects[i].w && y < rects[i].y + rects[i].h)
            return i;
    return -1;
}
} // namespace reza::sample_drop
