#pragma once

// Per-voice drum compressor (Comp-B). Feed-forward, peak-dominated detector
// (85 % peak + 15 % fast RMS) on a partially high-passed sidechain (80 Hz), 4 dB soft knee and
// gain-reduction ballistics in the log (dB) domain. Pure C++17, zero JUCE, zero allocations.
// With Thresh Off and no makeup, process (x) returns x untouched (bit exact) and the GR reads 0.

#include "DspPrimitives.h"

#include <array>
#include <cmath>

namespace reza::dsp
{

enum class ChannelCompMode
{
    Punch = 0, // 12 ms attack, 75 ms release: lets the transient through, tightens body and tail
    Fast  = 1  // 1.5 ms attack, 55 ms release: catches peaks, fattens the body
};

/** Targets for the four compressor controls (defaults are the neutral, bit-exact bypass). */
struct ChannelCompSettings
{
    float threshDb = 0.0f;  // -42 .. 0 dB, >= -0.05 dB = Off
    float ratio    = 4.0f;  // 1.5 .. 12
    float makeupDb = 0.0f;  // 0 .. +12 dB
    ChannelCompMode mode = ChannelCompMode::Punch;
};

class ChannelComp
{
public:
    static constexpr float kThreshMinDb   = -42.0f;
    static constexpr float kThreshOffDb   = -0.05f;
    static constexpr float kRatioMin      = 1.5f;
    static constexpr float kRatioMax      = 12.0f;
    static constexpr float kMakeupMaxDb   = 12.0f;
    static constexpr float kMakeupOffDb   = 1.0e-4f;
    static constexpr float kKneeDb        = 4.0f;
    static constexpr float kSmoothMs      = 5.0f;
    static constexpr float kScHpfHz       = 80.0f;
    static constexpr float kScHpfShare    = 0.60f;
    static constexpr float kPeakShare     = 0.85f;
    static constexpr float kRmsMs         = 5.0f;
    static constexpr float kPunchAttackMs = 12.0f;
    static constexpr float kPunchReleaseMs = 75.0f;
    static constexpr float kFastAttackMs  = 1.5f;
    static constexpr float kFastReleaseMs = 55.0f;

    // The peak is the maximum over the last one to two 12 ms blocks, so every window holds at least one
    // crest of a kick fundamental down to ~42 Hz: the 808 kick (47.7 Hz, 21 ms cycle) leaves no ripple.
    static constexpr float kPeakBlockMs = 12.0f;

    // The slope fades in over the first dB below Off, so engaging Thresh has no step.
    static constexpr float kSlopeFadeDb = 1.0f;

    // Below this the remaining reduction is inaudible (gain 1.00001) and the envelope lands on 0.
    static constexpr float kGrSnapDb = 1.0e-4f;

    void prepare (double sr) noexcept
    {
        sampleRate = static_cast<float> (sr > 1000.0 ? sr : 44100.0);
        threshSmooth.prepare (sampleRate, kSmoothMs);
        ratioSmooth.prepare (sampleRate, kSmoothMs);
        makeupSmooth.prepare (sampleRate, kSmoothMs);

        const float omega = kTwoPi * kScHpfHz / sampleRate;
        scCoeff = omega / (1.0f + omega);
        rmsCoeff = timeCoeff (kRmsMs);
        attackCoeff[0] = timeCoeff (kPunchAttackMs);
        releaseCoeff[0] = timeCoeff (kPunchReleaseMs);
        attackCoeff[1] = timeCoeff (kFastAttackMs);
        releaseCoeff[1] = timeCoeff (kFastReleaseMs);
        peakBlockLen = std::max (1, static_cast<int> (std::lround (sampleRate * kPeakBlockMs * 0.001f)));
        reset();
    }

    void reset() noexcept
    {
        const ChannelCompSettings neutral;
        threshSmooth.snap (neutral.threshDb);
        ratioSmooth.snap (neutral.ratio);
        makeupSmooth.snap (neutral.makeupDb);
        resetDetector();
        grDb = 0.0f;
        initialized = false;
    }

    /** One mono sample. Settings are targets; Thresh, Ratio and Makeup glide over 5 ms, Mode switches the
     *  ballistics without touching the envelope. */
    float process (float in, const ChannelCompSettings& s) noexcept
    {
        const float tThresh = clampf (s.threshDb, kThreshMinDb, 0.0f);
        const float tRatio  = clampf (s.ratio, kRatioMin, kRatioMax);
        const float tMakeup = clampf (s.makeupDb, 0.0f, kMakeupMaxDb);

        if (! initialized)
        {
            threshSmooth.snap (tThresh);
            ratioSmooth.snap (tRatio);
            makeupSmooth.snap (tMakeup);
            initialized = true;
        }
        else
        {
            threshSmooth.setTarget (tThresh);
            ratioSmooth.setTarget (tRatio);
            makeupSmooth.setTarget (tMakeup);
        }

        const float threshDb = threshSmooth.next();
        const float ratio    = ratioSmooth.next();
        const float makeupDb = makeupSmooth.next();

        const float slopeScale = clampf ((kThreshOffDb - threshDb) / kSlopeFadeDb, 0.0f, 1.0f);

        if (slopeScale <= 0.0f && grDb <= 0.0f)
        {
            if (detectorActive)
                resetDetector();
            if (makeupDb <= kMakeupOffDb)
                return in;
            return sanitize (in * std::exp (makeupDb * kDbToLn));
        }

        const float x = sanitize (in);
        float targetGr = 0.0f;

        if (slopeScale > 0.0f)
        {
            detectorActive = true;

            // Sidechain: 60 % one-pole HPF at 80 Hz + 40 % full band.
            scLp = sanitize (scLp + scCoeff * (x - scLp));
            const float det = kScHpfShare * (x - scLp) + (1.0f - kScHpfShare) * x;
            const float absDet = std::fabs (det);

            blockMax = std::max (blockMax, absDet);
            const float peak = std::max (blockMax, prevBlockMax);
            if (++blockCount >= peakBlockLen)
            {
                prevBlockMax = blockMax;
                blockMax = 0.0f;
                blockCount = 0;
            }

            rmsSq = sanitize (rmsSq + rmsCoeff * (det * det - rmsSq));
            const float level = kPeakShare * peak + (1.0f - kPeakShare) * std::sqrt (std::max (0.0f, rmsSq));

            if (level > 1.0e-6f)
            {
                const float slope = (1.0f - 1.0f / ratio) * slopeScale;
                targetGr = staticReductionDb (20.0f * std::log10 (level) - threshDb, slope);
            }
        }
        else if (detectorActive)
        {
            resetDetector();
        }

        const std::size_t m = (s.mode == ChannelCompMode::Fast) ? 1u : 0u;
        lastMode = m;
        const float coeff = (targetGr > grDb) ? attackCoeff[m] : releaseCoeff[m];
        grDb = sanitize (grDb + coeff * (targetGr - grDb));
        if (targetGr <= 0.0f && grDb < kGrSnapDb)
            grDb = 0.0f;

        return sanitize (x * std::exp ((makeupDb - grDb) * kDbToLn));
    }

    /**
     * Brings the detector up to date after `numSamples` of silent input a sleeping slot did not process:
     * the sidechain and RMS memories decay, the reduction releases, and the 12 ms peak blocks keep their phase, as
     * process (0) would have done them. Thresh, Ratio and Makeup snap to their targets on the next process.
     */
    void skipSilence (int numSamples) noexcept
    {
        initialized = false;
        if (numSamples <= 0)
            return;

        const float n = static_cast<float> (numSamples);
        if (detectorActive)
        {
            scLp *= std::pow (1.0f - scCoeff, n);
            rmsSq *= std::pow (1.0f - rmsCoeff, n);
            const int toBoundary = peakBlockLen - blockCount; // samples until the current block closes
            if (numSamples >= toBoundary)
            {
                prevBlockMax = (numSamples - toBoundary >= peakBlockLen) ? 0.0f : blockMax;
                blockMax = 0.0f;
                blockCount = (numSamples - toBoundary) % peakBlockLen;
            }
            else
            {
                blockCount += numSamples;
            }
        }
        grDb *= std::pow (1.0f - releaseCoeff[lastMode], n);
        if (grDb < kGrSnapDb)
            grDb = 0.0f;
    }

    /** Current gain reduction in dB (>= 0; 0 when bypassed). */
    float gainReductionDb() const noexcept { return grDb; }

    /** Soft-knee (4 dB) static gain reduction for a detector level `over` dB above the threshold. */
    static float staticReductionDb (float over, float slope) noexcept
    {
        if (over > 0.5f * kKneeDb)
            return over * slope;
        if (over > -0.5f * kKneeDb)
        {
            const float t = over + 0.5f * kKneeDb;
            return slope * (t * t) / (2.0f * kKneeDb);
        }
        return 0.0f;
    }

private:
    static constexpr float kDbToLn = 0.11512925464970229f; // ln (10) / 20

    float timeCoeff (float ms) const noexcept
    {
        const float samples = std::max (1.0f, sampleRate * ms * 0.001f);
        return 1.0f - std::exp (-1.0f / samples);
    }

    void resetDetector() noexcept
    {
        scLp = 0.0f;
        rmsSq = 0.0f;
        blockMax = 0.0f;
        prevBlockMax = 0.0f;
        blockCount = 0;
        detectorActive = false;
    }

    float sampleRate = 44100.0f;
    SmoothParam threshSmooth, ratioSmooth, makeupSmooth;
    float scCoeff = 0.01f;
    float rmsCoeff = 0.01f;
    std::array<float, 2> attackCoeff { 0.01f, 0.01f };
    std::array<float, 2> releaseCoeff { 0.001f, 0.001f };
    int peakBlockLen = 1;

    float scLp = 0.0f;
    float rmsSq = 0.0f;
    float blockMax = 0.0f;
    float prevBlockMax = 0.0f;
    int blockCount = 0;
    bool detectorActive = false;
    float grDb = 0.0f;
    std::size_t lastMode = 0u; // ballistics of the last process, for skipSilence
    bool initialized = false;
};

} // namespace reza::dsp
