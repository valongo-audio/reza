#pragma once

// Stereo Drum Buss Master Bus for Reza:
//   Dry Tap -> Glue VCA -> Drive (Soft / Crunch / Hard) -> Transients (-/+ bipolar) -> Boom (55 Hz sub)
//   -> Tilt EQ (+/-6.5 dB) -> Parallel Dry/Wet Mix -> DC Blocker -> Output -> Soft Clip (-0.5 dBFS ceiling).
// Pure C++17, zero JUCE dependency, zero allocations, zero locks, zero latency.

#include "../RezaParams.h"
#include "DspPrimitives.h"

#include <atomic>
#include <cmath>

namespace reza::dsp
{

/** Master Drum Buss control snapshot (normalized ranges except outputDb). */
struct MasterControl
{
    float glue01              = 0.15f; // 0 .. 1
    float drive01             = 0.12f; // 0 .. 1
    MasterDriveMode driveMode = MasterDriveMode::Soft;
    float transients          = 0.0f;  // -1 .. +1
    float boom01              = 0.0f;  // 0 .. 1
    float tilt                = 0.0f;  // -1 .. +1
    float mix01               = 1.0f;  // 0 .. 1 (parallel Dry/Wet)
    bool softClip             = true;
    float outputDb            = 0.0f;  // -60 .. +6 dB
};

/** Stereo Drum Buss processor for punchy, cohesive, mix-ready drum bus shaping. */
class MasterBus
{
public:
    void prepare (double sr) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        const float fs = static_cast<float> (sampleRate);

        tiltL.prepare (sampleRate);
        tiltR.prepare (sampleRate);
        boomL.prepare (sampleRate);
        boomR.prepare (sampleRate);
        dcL.prepare (sampleRate);
        dcR.prepare (sampleRate);

        glueSmooth.prepare (sampleRate, 6.0f);
        driveSmooth.prepare (sampleRate, 6.0f);
        transSmooth.prepare (sampleRate, 6.0f);
        boomSmooth.prepare (sampleRate, 6.0f);
        tiltSmooth.prepare (sampleRate, 6.0f);
        mixSmooth.prepare (sampleRate, 6.0f);
        clipSmooth.prepare (sampleRate, 4.0f);
        outGainSmooth.prepare (sampleRate, 5.0f);

        // Stereo-linked VCA glue compressor ballistics: ~10 ms attack, ~72 ms release, ~14 ms RMS window, 45 Hz SC HPF
        attackCoeff  = 1.0f - std::exp (-1.0f / std::max (1.0f, fs * 0.010f));
        releaseCoeff = 1.0f - std::exp (-1.0f / std::max (1.0f, fs * 0.072f));
        rmsCoeff     = 1.0f - std::exp (-1.0f / std::max (1.0f, fs * 0.014f));

        const float scOmega = kTwoPi * 45.0f / fs;
        scHpCoeff = clampf (scOmega / (1.0f + scOmega), 0.0005f, 0.5f);

        // Drive tone & crossover filters:
        // Soft mode: ~360 Hz transformer low heft + ~8.5 kHz tape HF silk
        warmLoCoeff = onePoleCoeff (360.0f, fs);
        warmHiCoeff = onePoleCoeff (8500.0f, fs);
        // Crunch mode: 260 Hz clean sub split + 7.2 kHz mid-high saturation focus
        crunchLoCoeff = onePoleCoeff (260.0f, fs);
        crunchHiCoeff = onePoleCoeff (7200.0f, fs);

        // Dual-envelope Transient Shaper ballistics:
        // Fast follower: 0.7 ms attack, 18 ms release
        // Slow follower: 22 ms attack, 140 ms release
        transFastAtt = 1.0f - std::exp (-1.0f / std::max (1.0f, fs * 0.0007f));
        transFastRel = 1.0f - std::exp (-1.0f / std::max (1.0f, fs * 0.018f));
        transSlowAtt = 1.0f - std::exp (-1.0f / std::max (1.0f, fs * 0.022f));
        transSlowRel = 1.0f - std::exp (-1.0f / std::max (1.0f, fs * 0.140f));
        transGainCoeff = 1.0f - std::exp (-1.0f / std::max (1.0f, fs * 0.0015f));

        boomL.setParams (55.0f, 3.4f);
        boomR.setParams (55.0f, 3.4f);
        lastBoomVal = -1.0f;

        reset();
    }

    void reset() noexcept
    {
        tiltL.reset();
        tiltR.reset();
        boomL.reset();
        boomR.reset();
        dcL.reset();
        dcR.reset();

        compEnv = 0.0f;
        rmsEnv = 0.0f;
        scLpL = scLpR = 0.0f;
        warmLoL = warmLoR = 0.0f;
        warmHiL = warmHiR = 0.0f;
        crunchLoL = crunchLoR = 0.0f;
        crunchHiL = crunchHiR = 0.0f;

        transFastEnv = 0.0f;
        transSlowEnv = 0.0f;
        transGainState = 1.0f;
        lastBoomVal = -1.0f;
        paramsInitialized = false;

        glueSmooth.snap (0.15f);
        driveSmooth.snap (0.12f);
        transSmooth.snap (0.0f);
        boomSmooth.snap (0.0f);
        tiltSmooth.snap (0.0f);
        mixSmooth.snap (1.0f);
        clipSmooth.snap (1.0f);
        outGainSmooth.snap (1.0f);

        resetMeters();
    }

    void processSample (float& left, float& right, const MasterControl& ctrl) noexcept
    {
        const float targetGlue  = clampf (ctrl.glue01, 0.0f, 1.0f);
        const float targetDrive = clampf (ctrl.drive01, 0.0f, 1.0f);
        const float targetTrans = clampf (ctrl.transients, -1.0f, 1.0f);
        const float targetBoom  = clampf (ctrl.boom01, 0.0f, 1.0f);
        const float targetTilt  = clampf (ctrl.tilt, -1.0f, 1.0f);
        const float targetMix   = clampf (ctrl.mix01, 0.0f, 1.0f);
        const float targetClip  = ctrl.softClip ? 1.0f : 0.0f;
        const float targetOut   = dbToGain (clampf (ctrl.outputDb, -60.0f, 6.0f));

        if (! paramsInitialized)
        {
            glueSmooth.snap (targetGlue);
            driveSmooth.snap (targetDrive);
            transSmooth.snap (targetTrans);
            boomSmooth.snap (targetBoom);
            tiltSmooth.snap (targetTilt);
            mixSmooth.snap (targetMix);
            clipSmooth.snap (targetClip);
            outGainSmooth.snap (targetOut);
            paramsInitialized = true;
        }
        else
        {
            glueSmooth.setTarget (targetGlue);
            driveSmooth.setTarget (targetDrive);
            transSmooth.setTarget (targetTrans);
            boomSmooth.setTarget (targetBoom);
            tiltSmooth.setTarget (targetTilt);
            mixSmooth.setTarget (targetMix);
            clipSmooth.setTarget (targetClip);
            outGainSmooth.setTarget (targetOut);
        }

        const float dryL = sanitize (left);
        const float dryR = sanitize (right);
        float l = dryL;
        float r = dryR;

        // 1. Stereo-linked VCA Glue Compressor (10 ms attack, 72 ms release, gentle 45 Hz sub-rumble SC HPF)
        const float glue = glueSmooth.next();
        scLpL = sanitize (scLpL + scHpCoeff * (l - scLpL));
        scLpR = sanitize (scLpR + scHpCoeff * (r - scLpR));
        const float detL = 0.55f * (l - scLpL) + 0.45f * l;
        const float detR = 0.55f * (r - scLpR) + 0.45f * r;

        const float stereoPeak = std::max (std::fabs (detL), std::fabs (detR));
        const float stereoSq = 0.5f * (detL * detL + detR * detR);
        rmsEnv = sanitize (rmsEnv + rmsCoeff * (stereoSq - rmsEnv));
        const float detector = 0.72f * stereoPeak + 0.28f * std::sqrt (std::max (0.0f, rmsEnv));

        const float envCoeff = (detector > compEnv) ? attackCoeff : releaseCoeff;
        compEnv = sanitize (compEnv + envCoeff * (detector - compEnv));

        float grDb = 0.0f;
        if (glue > 1.0e-4f)
        {
            const float glueCurve = std::pow (glue, 0.72f);
            const float threshDb = -14.5f - glueCurve * 16.5f;
            const float envDb = (compEnv > 1.0e-6f) ? (20.0f * std::log10 (compEnv)) : -120.0f;

            const float ratio = 3.0f + glue * 1.8f;
            // The slope fades in over the first 8% so that leaving the 0% bypass has no step.
            const float slope = (1.0f - (1.0f / ratio)) * std::min (1.0f, glue / 0.08f);

            grDb = glueReductionDb (envDb - threshDb, slope);

            // Makeup follows the same static curve, read at the detector level of a typical kit hit, so it
            // tracks the real reduction instead of lifting a bus that is not being compressed.
            const float makeupDb = kGlueMakeupShare * glueReductionDb (kGlueRefEnvDb - threshDb, slope);
            const float compGain = std::pow (10.0f, (makeupDb - grDb) * 0.05f);
            l *= compGain;
            r *= compGain;
        }
        gainReductionDb.store (grDb, std::memory_order_relaxed);
        updatePeak (peakGainReductionDb, grDb);

        // 2. Drive (Soft / Crunch / Hard) — exact bypass at 0%
        const float drive = driveSmooth.next();
        if (drive > 1.0e-4f)
        {
            switch (ctrl.driveMode)
            {
                case MasterDriveMode::Soft:
                    l = processDriveSoft (l, drive, warmLoL, warmHiL);
                    r = processDriveSoft (r, drive, warmLoR, warmHiR);
                    break;

                case MasterDriveMode::Crunch:
                    l = processDriveCrunch (l, drive, crunchLoL, crunchHiL);
                    r = processDriveCrunch (r, drive, crunchLoR, crunchHiR);
                    break;

                case MasterDriveMode::Hard:
                case MasterDriveMode::Count:
                    l = processDriveHard (l, drive);
                    r = processDriveHard (r, drive);
                    break;
            }
        }
        else
        {
            // Keep tone filter states warm without coloring dry bypass
            warmLoL   = sanitize (warmLoL   + warmLoCoeff   * (l - warmLoL));
            warmLoR   = sanitize (warmLoR   + warmLoCoeff   * (r - warmLoR));
            warmHiL   = sanitize (warmHiL   + warmHiCoeff   * (l - warmHiL));
            warmHiR   = sanitize (warmHiR   + warmHiCoeff   * (r - warmHiR));
            crunchLoL = sanitize (crunchLoL + crunchLoCoeff * (l - crunchLoL));
            crunchLoR = sanitize (crunchLoR + crunchLoCoeff * (r - crunchLoR));
            crunchHiL = sanitize (crunchHiL + crunchHiCoeff * (l - crunchHiL));
            crunchHiR = sanitize (crunchHiR + crunchHiCoeff * (r - crunchHiR));
        }

        // 3. Bipolar Transient Shaper (-100% tightens/dries tails; +100% punches attacks; 0% = exact bypass)
        const float trans = transSmooth.next();
        const float transDet = std::max (std::fabs (l), std::fabs (r));
        const float fastC = (transDet > transFastEnv) ? transFastAtt : transFastRel;
        const float slowC = (transDet > transSlowEnv) ? transSlowAtt : transSlowRel;
        transFastEnv = sanitize (transFastEnv + fastC * (transDet - transFastEnv));
        transSlowEnv = sanitize (transSlowEnv + slowC * (transDet - transSlowEnv));

        if (std::fabs (trans) > 1.0e-4f)
        {
            float targetGain = 1.0f;
            if (trans > 0.0f)
            {
                // Positive: boost sharp attacks (fastEnv > slowEnv) up to ~+8.5 dB,
                // weighted by a smooth level gate so quiet ghost notes don't turn into spiky clicks.
                constexpr float kGhostFloor = 0.03f; // ~ -30.5 dBFS
                constexpr float kFullPunch  = 0.15f; // ~ -16.5 dBFS
                const float lvlNorm = clampf ((transFastEnv - kGhostFloor) / (kFullPunch - kGhostFloor), 0.0f, 1.0f);
                const float levelWeight = lvlNorm * lvlNorm * (3.0f - 2.0f * lvlNorm);

                const float diff = std::max (0.0f, transFastEnv - transSlowEnv);
                const float norm = diff / (transSlowEnv + 0.035f);
                const float boost = std::min (1.85f, norm * 1.45f) * levelWeight;
                targetGain = 1.0f + trans * boost;
            }
            else
            {
                // Negative: tighten sustain/decay tails cleanly while letting the initial transient cut through
                const float amt = -trans;
                const float ratio = transFastEnv / (transSlowEnv + 1.0e-4f);
                // When fastEnv <= slowEnv we are in the body/tail; smoothly duck down to -12 dB
                const float tailRegion = clampf (1.15f - ratio * 0.85f, 0.0f, 1.0f);
                targetGain = clampf (1.0f - amt * tailRegion * 0.82f, 0.18f, 1.0f);
            }
            transGainState = sanitize (transGainState + transGainCoeff * (targetGain - transGainState));
            l *= transGainState;
            r *= transGainState;
        }
        else
        {
            transGainState = sanitize (transGainState + transGainCoeff * (1.0f - transGainState));
        }

        // 4. Boom: 55 Hz resonant sub-bass enhancer (0% = exact bypass). The band-pass keeps part of its
        // resonant gain, so a short kick leaves a ringing sub tail, and a soft ceiling at the real bus
        // headroom bounds what is added.
        const float boom = boomSmooth.next();
        if (boom > 1.0e-4f)
        {
            if (std::fabs (boom - lastBoomVal) > 0.002f)
            {
                const float q = kBoomMinQ + boom * kBoomQSpan;
                boomL.setParams (55.0f, q);
                boomR.setParams (55.0f, q);
                boomDrive = kBoomResGain / std::sqrt (q);
                lastBoomVal = boom;
            }
            const float subL = kBoomCeiling * std::tanh (boomL.processBP (l) * boomDrive / kBoomCeiling);
            const float subR = kBoomCeiling * std::tanh (boomR.processBP (r) * boomDrive / kBoomCeiling);
            const float boomGain = std::pow (boom, 0.85f);
            l += subL * boomGain;
            r += subR * boomGain;
        }
        else
        {
            (void) boomL.processBP (l);
            (void) boomR.processBP (r);
        }

        // 5. Tilt EQ (+/-6.5 dB around 950 Hz, exact bypass when tilt == 0)
        const float tiltVal = tiltSmooth.next();
        if (std::fabs (tiltVal) > 1.0e-5f)
        {
            l = tiltL.process (l, tiltVal);
            r = tiltR.process (r, tiltVal);
        }
        else
        {
            (void) tiltL.process (l, 0.0f);
            (void) tiltR.process (r, 0.0f);
        }

        // 6. Parallel Dry/Wet Mix (0% = pure dry bypass of Drum Buss processing; 100% = full wet)
        const float mix = mixSmooth.next();
        if (mix < 0.9999f)
        {
            l = dryL * (1.0f - mix) + l * mix;
            r = dryR * (1.0f - mix) + r * mix;
        }

        // 7. DC Blocker (before soft clipper so clipping stays symmetric and ceiling is exact)
        l = sanitize (dcL.process (l));
        r = sanitize (dcR.process (r));

        // 8. Output Gain (smoothed), before the clipper so that the ceiling holds at any Output level
        const float outGain = outGainSmooth.next();
        l = sanitize (l * outGain);
        r = sanitize (r * outGain);

        // 9. Master Soft Clipper (instant -0.5 dBFS safety ceiling when engaged, unity gain below knee)
        const float clipMix = clipSmooth.next();
        if (ctrl.softClip)
        {
            l = masterSoftClip (l, 1.0f);
            r = masterSoftClip (r, 1.0f);
        }
        else if (clipMix > 1.0e-5f)
        {
            l = l * (1.0f - clipMix) + masterSoftClip (l, 1.0f) * clipMix;
            r = r * (1.0f - clipMix) + masterSoftClip (r, 1.0f) * clipMix;
        }
        l = sanitize (l);
        r = sanitize (r);

        left = l;
        right = r;

        updatePeak (peakL, std::fabs (l));
        updatePeak (peakR, std::fabs (r));
    }

    void processBlock (float* left, float* right, int numSamples, const MasterControl& ctrl) noexcept
    {
        if (left == nullptr || right == nullptr || numSamples <= 0)
            return;

        for (int i = 0; i < numSamples; ++i)
            processSample (left[i], right[i], ctrl);
    }

    float getGainReductionDb() const noexcept     { return gainReductionDb.load (std::memory_order_relaxed); }
    float getPeakGainReductionDb() const noexcept { return peakGainReductionDb.load (std::memory_order_relaxed); }
    float consumeGainReductionDb() noexcept       { return peakGainReductionDb.exchange (0.0f, std::memory_order_relaxed); }

    float getPeakL() const noexcept { return peakL.load (std::memory_order_relaxed); }
    float getPeakR() const noexcept { return peakR.load (std::memory_order_relaxed); }
    float consumePeakL() noexcept   { return peakL.exchange (0.0f, std::memory_order_relaxed); }
    float consumePeakR() noexcept   { return peakR.exchange (0.0f, std::memory_order_relaxed); }

    void resetMeters() noexcept
    {
        gainReductionDb.store (0.0f, std::memory_order_relaxed);
        peakGainReductionDb.store (0.0f, std::memory_order_relaxed);
        peakL.store (0.0f, std::memory_order_relaxed);
        peakR.store (0.0f, std::memory_order_relaxed);
    }

private:
    static float onePoleCoeff (float cutoffHz, float fs) noexcept
    {
        const float omega = kTwoPi * cutoffHz / fs;
        return clampf (omega / (1.0f + omega), 0.0005f, 0.95f);
    }

    // Glue tuning. A kit reaches the bus with peaks of ~0.2 .. 0.45, which the 10 ms detector
    // reads as roughly -19 .. -15 dB on kick hits.
    static constexpr float kGlueRefEnvDb = -18.0f;
    static constexpr float kGlueMakeupShare = 0.75f;

    /** Soft-knee (4.5 dB) static gain reduction for a detector level `over` dB above the threshold. */
    static float glueReductionDb (float over, float slope) noexcept
    {
        constexpr float kKneeDb = 4.5f;
        if (over > 0.5f * kKneeDb)
            return over * slope;
        if (over > -0.5f * kKneeDb)
        {
            const float x = over + 0.5f * kKneeDb;
            return slope * (x * x) / (2.0f * kKneeDb);
        }
        return 0.0f;
    }

    // Boom tuning: Q 5 -> 12 (ring time constant ~29 -> 69 ms).
    static constexpr float kBoomMinQ = 5.0f;
    static constexpr float kBoomQSpan = 7.0f;
    static constexpr float kBoomResGain = 2.0f;
    static constexpr float kBoomCeiling = 0.32f;

    // Master Drive shapers. All three are y = makeup * (kDriveRef / g) * f (g * x / kDriveRef):
    // kDriveRef is the level a kit really puts on the bus (peaks ~0.2 .. 0.45 per channel), the input gain
    // g grows from 0 (identity, so each mode is continuous from drive = 0), and makeup is the only
    // small-signal gain, bounded per mode (Soft +5.1, Crunch +4.5, Hard +7.2 dB at 100%) so that a kit keeps
    // roughly its loudness while its peaks round down.
    static constexpr float kDriveRef = 0.28f;

    static float driveInputGain (float maxGain, float drive01) noexcept
    {
        return maxGain * drive01 * std::sqrt (std::sqrt (drive01));
    }

    /** SOFT: Warm analog tape/transformer saturation (asymmetric, gradual algebraic knee), low heft & HF silk. */
    float processDriveSoft (float x, float drive01, float& loState, float& hiState) noexcept
    {
        loState = sanitize (loState + warmLoCoeff * (x - loState));
        const float shapedIn = x + loState * (0.16f * drive01);

        // The negative half clips later (even harmonics); both halves keep the same slope through zero.
        const float g = driveInputGain (2.8f, drive01);
        const float ceil = (shapedIn >= 0.0f) ? 1.0f : 1.0f + 0.42f * drive01;
        const float makeup = 1.0f + 0.80f * drive01;
        const float u = g * shapedIn / (kDriveRef * ceil);
        float y = makeup * ceil * (kDriveRef / g) * (u / std::sqrt (1.0f + u * u));

        hiState = sanitize (hiState + warmHiCoeff * (y - hiState));
        const float hfTame = 0.22f * drive01;
        y = y * (1.0f - hfTame) + hiState * hfTame;
        return y;
    }

    /** CRUNCH: Mid-high focused saturation (~260 Hz - 7.2 kHz) preserving clean sub-bass. */
    float processDriveCrunch (float x, float drive01, float& loState, float& hiState) noexcept
    {
        loState = sanitize (loState + crunchLoCoeff * (x - loState));
        const float subClean = loState;
        const float upper = x - subClean;

        hiState = sanitize (hiState + crunchHiCoeff * (upper - hiState));
        const float midBand = hiState;         // ~260 Hz .. 7.2 kHz crunch target
        const float airBand = upper - midBand; // > 7.2 kHz crisp air

        const float g = driveInputGain (5.0f, drive01);
        const float ceil = (midBand >= 0.0f) ? 1.0f : 1.20f;
        const float makeup = 1.0f + 0.68f * drive01;
        const float u = g * midBand / (kDriveRef * ceil);
        const float crunchedMid = makeup * ceil * (kDriveRef / g) * std::tanh (u);

        // Subtle air presence boost at high crunch without harsh fizz
        return subClean + crunchedMid + airBand * (1.0f + 0.10f * drive01);
    }

    /** HARD: Aggressive full-band club overdrive / asymmetric diode clipper (tight 4th-order knee). */
    static float processDriveHard (float x, float drive01) noexcept
    {
        const float g = driveInputGain (5.5f, drive01);
        const float ceil = (x >= 0.0f) ? 1.0f : 1.30f;
        const float makeup = 1.0f + 1.30f * drive01;
        const float u = g * x / (kDriveRef * ceil);
        const float u2 = u * u;
        return makeup * ceil * (kDriveRef / g) * (u / std::sqrt (std::sqrt (1.0f + u2 * u2)));
    }

    static void updatePeak (std::atomic<float>& atom, float val) noexcept
    {
        float prev = atom.load (std::memory_order_relaxed);
        while (val > prev && ! atom.compare_exchange_weak (prev, val, std::memory_order_relaxed))
        {
        }
    }

    double sampleRate = 44100.0;

    TiltFilter tiltL;
    TiltFilter tiltR;
    SvfFilter boomL;
    SvfFilter boomR;
    DcBlocker dcL;
    DcBlocker dcR;

    SmoothParam glueSmooth;
    SmoothParam driveSmooth;
    SmoothParam transSmooth;
    SmoothParam boomSmooth;
    SmoothParam tiltSmooth;
    SmoothParam mixSmooth;
    SmoothParam clipSmooth;
    SmoothParam outGainSmooth;

    float attackCoeff = 0.002f;
    float releaseCoeff = 0.0003f;
    float rmsCoeff = 0.001f;
    float scHpCoeff = 0.006f;
    float warmLoCoeff = 0.045f;
    float warmHiCoeff = 0.55f;
    float crunchLoCoeff = 0.032f;
    float crunchHiCoeff = 0.48f;

    float transFastAtt = 0.03f;
    float transFastRel = 0.001f;
    float transSlowAtt = 0.001f;
    float transSlowRel = 0.00015f;
    float transGainCoeff = 0.015f;

    float compEnv = 0.0f;
    float rmsEnv = 0.0f;
    float scLpL = 0.0f, scLpR = 0.0f;
    float warmLoL = 0.0f, warmLoR = 0.0f;
    float warmHiL = 0.0f, warmHiR = 0.0f;
    float crunchLoL = 0.0f, crunchLoR = 0.0f;
    float crunchHiL = 0.0f, crunchHiR = 0.0f;

    float transFastEnv = 0.0f;
    float transSlowEnv = 0.0f;
    float transGainState = 1.0f;
    float lastBoomVal = -1.0f;
    float boomDrive = 0.0f;
    bool paramsInitialized = false;

    std::atomic<float> gainReductionDb { 0.0f };
    std::atomic<float> peakGainReductionDb { 0.0f };
    std::atomic<float> peakL { 0.0f };
    std::atomic<float> peakR { 0.0f };
};

} // namespace reza::dsp
