#pragma once

// SCULPT: per-slot design layer after the engine and the Sample Layer, before ChannelStrip.
// Four blocks in series, COLOR -> FILTER ENV -> SNAP -> EXCITE. Pure C++17, no JUCE, no allocations, no locks;
// only DspPrimitives.h. One mono instance per slot.
//
// Level: the chain works on u = x * trim (the level at the input of the strip) and returns y / trim. The memoryless
// non-linear stages (Fold, Bits, Excite, the band saturation of the filter) also normalise by the hit level
// (instant-attack peak follower, 500 ms release), so they colour a hat at -25 dBFS like a kick at -10 dBFS.
// Bypass: with every block at neutral (Color Amount, Snap and Excite <= 1e-4, Filter Off) and its 5 ms fade over,
// process() returns its input untouched (one branch). Each block skips the same way on its own and comes back with
// a 5 ms fade from the dry signal.

#include "DspPrimitives.h"

#include <array>
#include <cmath>

namespace reza::dsp
{

enum class SculptColorMode : int { Sub = 0, Fold, Metal, Bits };
inline constexpr int kSculptColorModes = 4;

enum class SculptFilterMode : int { Off = 0, LP, BP };

/** The 10 voice families of the 16 slots; COLOR Metal picks its ring frequency from them. */
enum class SculptFamily : int { Kick = 0, Snare, Clap, Hat, Tom, Rim, Cowbell, Cymbal, Conga, Shaker };

inline constexpr SculptFamily sculptFamilyForSlot (int slot) noexcept
{
    constexpr SculptFamily table[16] = {
        SculptFamily::Kick,  SculptFamily::Snare, SculptFamily::Clap,  SculptFamily::Hat,     // Kick A, Snare A, Clap, CH
        SculptFamily::Hat,   SculptFamily::Tom,   SculptFamily::Rim,   SculptFamily::Cymbal,  // OH, Low Tom, Rim, Crash
        SculptFamily::Kick,  SculptFamily::Snare, SculptFamily::Tom,   SculptFamily::Conga,   // Kick B, Snare B, High Tom, Conga
        SculptFamily::Cowbell, SculptFamily::Cymbal, SculptFamily::Shaker, SculptFamily::Tom, // Cowbell, Ride, Shaker, Mid Tom
    };
    return (slot >= 0 && slot < 16) ? table[slot] : SculptFamily::Kick;
}

/** Ring frequency of COLOR Metal per family, 35-260 Hz: low and slow on skins, faster on metals. */
inline constexpr float sculptMetalHz (SculptFamily f) noexcept
{
    switch (f)
    {
        case SculptFamily::Kick:    return 35.0f;
        case SculptFamily::Tom:     return 55.0f;
        case SculptFamily::Conga:   return 75.0f;
        case SculptFamily::Snare:   return 95.0f;
        case SculptFamily::Clap:    return 120.0f;
        case SculptFamily::Rim:     return 150.0f;
        case SculptFamily::Cowbell: return 185.0f;
        case SculptFamily::Shaker:  return 210.0f;
        case SculptFamily::Hat:     return 240.0f;
        case SculptFamily::Cymbal:  return 260.0f;
    }
    return 35.0f;
}

/** Control values in DSP units (amounts 0..1, Env -1..1, frequencies in Hz). Defaults are the neutral layer. */
struct SculptSettings
{
    SculptColorMode colorMode = SculptColorMode::Sub;
    float colorAmount = 0.0f;
    SculptFilterMode filterMode = SculptFilterMode::Off;
    float cutoffHz = 1200.0f;
    float envAmount = 0.0f;
    float reso = 0.2f;
    float snapAmount = 0.0f;
    float snapHz = 400.0f;
    float exciteAmount = 0.0f;
    float focusHz = 1400.0f;
};

class VoiceChain
{
public:
    // ---- SCULPT tuning constants ---------------------------------------------------------------
    static constexpr float kBypassEps = 1.0e-4f;
    static constexpr float kFadeMs = 5.0f;
    static constexpr float kSnapGlideMs = 40.0f;     // Snap Amount and Freq: the cascade delays up to ~30 ms, a
                                                      // faster glide would pitch the tail like a Doppler
    static constexpr float kSubHz = 110.0f;
    static constexpr float kSubMaxGain = 0.7f;        // +shelf weight under 110 Hz at Amount 100 %
    static constexpr float kFoldDrive = 1.5f;         // extra input gain into wavefoldTek at Amount 100 %
    static constexpr float kCompMs = 5.0f;            // energy followers of the Fold / Excite gain match
    static constexpr float kFoldMakeupDb = -1.0f;     // static trim on top of the match (its mean overshoot)
    static constexpr float kBitsMax = 12.0f, kBitsMin = 4.0f;
    static constexpr float kClockMaxHz = 26000.0f, kClockMinHz = 8000.0f;
    static constexpr float kEnvOctaves = 4.0f;
    static constexpr float kEnvAttackMs = 1.0f;
    static constexpr float kQMin = 0.7f, kQMax = 12.0f;
    static constexpr float kBandSat = 2.5f;           // band state limit, in hit levels
    static constexpr int kSnapStages = 60;            // first-order all-passes (30 sections of Q 0.35)
    static constexpr float kSnapLoRatio = 0.4069f, kSnapHiRatio = 2.4574f; // the two real poles of Q 0.35
    static constexpr float kExciteDrive = 3.0f, kExciteBias = 0.3f, kExciteMaxGain = 3.0f;
    static constexpr float kLevelReleaseMs = 500.0f;
    static constexpr float kBitsEnvReleaseMs = 3.0f;  // Bits quantiser floor follows the hit envelope
    static constexpr float kLevelFloor = 1.0e-4f;     // in u (strip input) units, about -80 dBFS

    void prepare (double sampleRate, SculptFamily family = SculptFamily::Kick, float trimGain = 1.0f) noexcept
    {
        sr = static_cast<float> (sampleRate > 1000.0 ? sampleRate : 44100.0);
        trim = trimGain > 1.0e-3f ? trimGain : 1.0f;
        invTrim = 1.0f / trim;
        metalHz = sculptMetalHz (family);

        colorAmt.prepare (sr, kFadeMs);
        for (auto& w : modeW)
            w.prepare (sr, kFadeMs);
        wLP.prepare (sr, kFadeMs);
        wBP.prepare (sr, kFadeMs);
        cutLog2.prepare (sr, kFadeMs);
        envAmt.prepare (sr, kFadeMs);
        resoSm.prepare (sr, kFadeMs);
        snapAmt.prepare (sr, kSnapGlideMs);
        snapLog2.prepare (sr, kSnapGlideMs);
        excAmt.prepare (sr, kFadeMs);
        focusLog2.prepare (sr, kFadeMs);

        const float gateStep = 1.0f / std::max (1.0f, sr * kFadeMs * 0.001f);
        colorGate.step = filterGate.step = snapGate.step = exciteGate.step = gateStep;
        subCoef = 1.0f - std::exp (-kTwoPi * kSubHz / sr);
        levelRelease = std::exp (-1.0f / (sr * kLevelReleaseMs * 0.001f));
        bitsEnvRelease = std::exp (-1.0f / (sr * kBitsEnvReleaseMs * 0.001f));
        ampAttack = 1.0f - std::exp (-1.0f / (sr * 0.0005f));
        ampRelease = 1.0f - std::exp (-1.0f / (sr * 0.040f));
        envFollow = 1.0f - std::exp (-1.0f / (sr * 0.003f));
        envAttackStep = 1.0f / std::max (1.0f, sr * kEnvAttackMs * 0.001f);
        compCoef = 1.0f - std::exp (-1.0f / (sr * kCompMs * 0.001f));
        metalInc = metalHz / sr;
        bandRelease = std::exp (-1.0f / (sr * 0.050f));
        exciteT0 = std::tanh (kExciteBias);
        setSvf (metalHp, std::max (30.0f, 0.75f * metalHz), 0.707f);

        reset();
        setSettings (settings, true);
    }

    void reset() noexcept
    {
        level = 0.0f;
        amp = 0.0f;
        hitPeak = 0.0f;
        env = 0.0f;
        attacking = false;
        metalPhase = 0.0f;
        resetColor();
        resetFilter();
        resetSnap();
        resetExcite();
    }

    /** Sets the targets; cheap, call it once per block. `snapNow` jumps every smoother and fade to its target. */
    void setSettings (const SculptSettings& s, bool snapNow = false) noexcept
    {
        settings = s;
        const int mode = static_cast<int> (s.colorMode);
        const float camt = s.colorAmount > kBypassEps ? clampf (s.colorAmount, 0.0f, 1.0f) : 0.0f;
        const bool filtWanted = s.filterMode != SculptFilterMode::Off;
        const float samt = s.snapAmount > kBypassEps ? clampf (s.snapAmount, 0.0f, 1.0f) : 0.0f;
        const float eamt = s.exciteAmount > kBypassEps ? clampf (s.exciteAmount, 0.0f, 1.0f) : 0.0f;
        const float cut = std::log2 (clampf (s.cutoffHz, 20.0f, 20000.0f));
        const float envD = clampf (s.envAmount, -1.0f, 1.0f);
        const float res = clampf (s.reso, 0.0f, 1.0f);
        const float sHz = std::log2 (clampf (s.snapHz, 100.0f, 2000.0f));
        const float fHz = std::log2 (clampf (s.focusHz, 200.0f, 12000.0f));

        // A block that is fully off jumps to its new values and starts from clean memory; its 5 ms fade does the rest.
        const bool colorIdle = snapNow || ! colorOn;
        colorAmt.setTarget (camt);
        for (int m = 0; m < kSculptColorModes; ++m)
        {
            auto& w = modeW[static_cast<std::size_t> (m)];
            if (colorIdle)
                w.snap (m == mode ? 1.0f : 0.0f);
            else
                w.setTarget (m == mode ? 1.0f : 0.0f);
        }
        if (colorIdle && camt > 0.0f)
            colorAmt.snap (camt);
        if (! colorOn && camt > 0.0f)
        {
            resetColor();
            colorOn = true;
        }
        colorGate.setTarget (camt > 0.0f, snapNow);

        const bool filterIdle = snapNow || ! filterOn;
        cutLog2.setTarget (cut);
        envAmt.setTarget (envD);
        resoSm.setTarget (res);
        if (filtWanted)
        {
            const float lpT = s.filterMode == SculptFilterMode::LP ? 1.0f : 0.0f;
            wLP.setTarget (lpT);
            wBP.setTarget (1.0f - lpT);
            if (filterIdle)
            {
                wLP.snap (lpT);
                wBP.snap (1.0f - lpT);
            }
        }
        if (filterIdle)
        {
            cutLog2.snap (cut);
            envAmt.snap (envD);
            resoSm.snap (res);
        }
        if (! filterOn && filtWanted)
        {
            resetFilter();
            filterOn = true;
        }
        filterGate.setTarget (filtWanted, snapNow);

        const bool snapIdle = snapNow || ! snapOn;
        snapAmt.setTarget (samt);
        snapLog2.setTarget (sHz);
        if (snapIdle)
        {
            snapLog2.snap (sHz);
            if (samt > 0.0f)
                snapAmt.snap (samt);
        }
        if (! snapOn && samt > 0.0f)
        {
            resetSnap();
            snapOn = true;
        }
        snapGate.setTarget (samt > 0.0f, snapNow);

        const bool exciteIdle = snapNow || ! exciteOn;
        excAmt.setTarget (eamt);
        focusLog2.setTarget (fHz);
        if (exciteIdle)
        {
            focusLog2.snap (fHz);
            if (eamt > 0.0f)
                excAmt.snap (eamt);
        }
        if (! exciteOn && eamt > 0.0f)
        {
            resetExcite();
            exciteOn = true;
        }
        exciteGate.setTarget (eamt > 0.0f, snapNow);

        if (snapNow)
        {
            colorOn = camt > 0.0f;
            filterOn = filtWanted;
            snapOn = samt > 0.0f;
            exciteOn = eamt > 0.0f;
        }
        active = colorOn || filterOn || snapOn || exciteOn;
    }

    /** Note on of the slot (velocity 0..1, before Vel Curve): restarts the filter envelope and the Metal phase. */
    void trigger (float velocity01) noexcept
    {
        velScale = 0.4f + 0.6f * clampf (velocity01, 0.0f, 1.0f);
        attacking = true;
        hitPeak = 0.0f;
        metalPhase = 0.0f;
    }

    /**
     * Brings the layer up to date after `numSamples` of silent input that a sleeping slot did not process:
     * the level followers decay as process (0) would have done them, so the next hit is normalised as if the slot
     * had kept running. The Bits clock is not here: tickSilentClock () keeps it turning while the slot sleeps. The
     * filter memories, already under -120 dBFS when the slot fell asleep, start from zero. Smoothers and fades are
     * the caller's: setSettings (s, true) right after.
     */
    void skipSilence (int numSamples) noexcept
    {
        if (! active || numSamples <= 0)
            return;

        const float n = static_cast<float> (numSamples);
        level *= std::pow (levelRelease, n);
        amp *= std::pow (1.0f - ampRelease, n);

        if (colorOn)
        {
            const float c = std::pow (1.0f - compCoef, n);
            foldIn *= c;
            foldWet *= c;
            if (bitsRunning())
                bitsEnv *= std::pow (bitsEnvRelease, n);
        }
        sub1 = sub2 = 0.0f;
        metalHp.ic1 = metalHp.ic2 = 0.0f;

        if (filterOn)
        {
            env = attacking ? env : env * std::pow (1.0f - envFollow, n);
            filt.ic1 = filt.ic2 = 0.0f;
        }

        for (auto& s : snapAp)
            s = {};

        if (exciteOn)
        {
            const float c = std::pow (1.0f - compCoef, n);
            excIn *= c;
            excOut *= c;
            bandLevel *= std::pow (bandRelease, n);
            excBand.ic1 = excBand.ic2 = 0.0f;
            excHp.ic1 = excHp.ic2 = 0.0f;
        }
    }

    /**
     * One silent sample of the Bits sample-and-hold clock, for a sleeping slot. Its phase adds up in float
     * one sample at a time, and which sample it lands on next is too sensitive to rounding for a closed form, so it
     * keeps turning exactly as in process (0): one add and one compare. Silence holds 0 at every tick.
     */
    void tickSilentClock() noexcept
    {
        if (! bitsRunning())
            return;
        bitsPhase += bitsInc;
        if (bitsPhase >= 1.0f)
        {
            bitsPhase -= std::floor (bitsPhase);
            bitsHeld = 0.0f;
        }
    }

    float process (float x) noexcept
    {
        if (! active)
            return x;

        float u = sanitize (x) * trim;
        trackLevel (u);

        if (colorOn)
            u = processColor (u);
        if (filterOn)
            u = processFilter (u);
        if (snapOn)
            u = processSnap (u);
        if (exciteOn)
            u = processExcite (u);

        active = colorOn || filterOn || snapOn || exciteOn;
        return sanitize (u * invTrim);
    }

    // ---- Introspection (tests and tools) -------------------------------------------------------------------
    bool isBypassed() const noexcept { return ! active; }
    bool colorActive() const noexcept { return colorOn; }
    bool filterActive() const noexcept { return filterOn; }
    bool snapActive() const noexcept { return snapOn; }
    bool exciteActive() const noexcept { return exciteOn; }
    float currentCutoffHz() const noexcept { return lastCutoffHz; }
    float envelope() const noexcept { return env; }

private:
    struct Svf
    {
        float g = 0.1f, k = 1.414f, a1 = 0.5f, a2 = 0.1f, a3 = 0.01f;
        float ic1 = 0.0f, ic2 = 0.0f;
    };

    /** First-order all-pass, direct form I. */
    struct AllPass1
    {
        float x1 = 0.0f, y1 = 0.0f;
    };

    /** Linear 5 ms fade between the dry signal (0) and the block (1). */
    struct Gate
    {
        float v = 0.0f, target = 0.0f, step = 0.005f;

        void setTarget (bool on, bool now) noexcept
        {
            target = on ? 1.0f : 0.0f;
            if (now)
                v = target;
        }

        float next() noexcept
        {
            v = v < target ? std::min (target, v + step) : std::max (target, v - step);
            return v;
        }

        bool closed() const noexcept { return v <= 0.0f && target <= 0.0f; }
    };

    static void setSvfG (Svf& f, float g, float q) noexcept
    {
        f.g = g;
        f.k = 1.0f / q;
        f.a1 = 1.0f / (1.0f + g * (g + f.k));
        f.a2 = g * f.a1;
        f.a3 = g * f.a2;
    }

    void setSvf (Svf& f, float hz, float q) const noexcept
    {
        setSvfG (f, std::tan (kPi * clampf (hz, 15.0f, sr * 0.45f) / sr), q);
    }

    /** One TPT step; returns v1 (band) and v2 (low) through the references. */
    static void tick (Svf& f, float v0, float& bp, float& lp) noexcept
    {
        const float v3 = v0 - f.ic2;
        bp = f.a1 * f.ic1 + f.a2 * v3;
        lp = f.ic2 + f.a2 * f.ic1 + f.a3 * v3;
        f.ic1 = sanitize (2.0f * bp - f.ic1);
        f.ic2 = sanitize (2.0f * lp - f.ic2);
    }

    /** Coefficient of the first-order all-pass (c + z^-1) / (1 + c z^-1) with its 90 degree point at `hz`. */
    float coefFor (float hz) const noexcept
    {
        const float t = std::tan (kPi * clampf (hz, 15.0f, sr * 0.45f) / sr);
        return (t - 1.0f) / (t + 1.0f);
    }

    void trackLevel (float u) noexcept
    {
        const float a = std::fabs (u);
        level = a > level ? a : level * levelRelease;
        amp += (a > amp ? ampAttack : ampRelease) * (a - amp);
        hitPeak = std::max (hitPeak, amp);
    }

    float hitLevel() const noexcept { return std::max (level, kLevelFloor); }

    /** True while process () runs colorBits (): the layer, COLOR and the Bits weight are all on. */
    bool bitsRunning() const noexcept
    {
        return active && colorOn && modeW[static_cast<std::size_t> (SculptColorMode::Bits)].value() > 0.0f;
    }

    // ---- 1 · COLOR -----------------------------------------------------------------------------------------
    void resetColor() noexcept
    {
        sub1 = sub2 = 0.0f;
        foldIn = foldWet = 0.0f;
        metalHp.ic1 = metalHp.ic2 = 0.0f;
        bitsPhase = 1.0f;
        bitsHeld = 0.0f;
        bitsEnv = 0.0f;
    }

    float processColor (float u) noexcept
    {
        const float a = colorAmt.next();
        float y = 0.0f;
        for (int m = 0; m < kSculptColorModes; ++m)
        {
            const float w = modeW[static_cast<std::size_t> (m)].next();
            if (w <= 0.0f)
                continue;
            float v = u;
            switch (static_cast<SculptColorMode> (m))
            {
                case SculptColorMode::Sub:   v = colorSub (u, a); break;
                case SculptColorMode::Fold:  v = colorFold (u, a); break;
                case SculptColorMode::Metal: v = colorMetal (u, a); break;
                case SculptColorMode::Bits:  v = colorBits (u, a); break;
            }
            y += w * v;
        }
        const float g = colorGate.next();
        if (colorGate.closed())
            colorOn = false;
        return u + g * (y - u);
    }

    /** Clean weight under 110 Hz: two one-pole low-passes added back in phase (lag under 50 degrees at 50 Hz). */
    float colorSub (float u, float a) noexcept
    {
        sub1 += subCoef * (u - sub1);
        sub2 += subCoef * (sub1 - sub2);
        sub1 = sanitize (sub1);
        sub2 = sanitize (sub2);
        return u + kSubMaxGain * a * sub2;
    }

    /** Sinusoidal folder (wavefoldTek) on the hit-normalised signal, energy-matched to the dry input. */
    float colorFold (float u, float a) noexcept
    {
        const float lvl = hitLevel();
        const float n = u / lvl;
        // divided by the square root of its small-signal slope: halves the level gap between folded peaks and tail
        const float drive = 1.0f + kFoldDrive * a;
        const float slope = drive * (1.0f + 2.10f * a) * (1.0f - 0.54f * a + 0.54f * 1.42f * a) / (1.0f + 0.48f * a);
        const float wet = lvl * wavefoldTek (n * drive, a) / std::sqrt (slope);
        foldIn += compCoef * (u * u - foldIn);
        foldWet += compCoef * (wet * wet - foldWet);
        const float comp = clampf (std::sqrt ((foldIn + 1.0e-14f) / (foldWet + 1.0e-14f)), 0.0625f, 16.0f);
        const float m = std::min (1.0f, 2.0f * a);
        const float makeup = std::exp (0.11512925f * kFoldMakeupDb * m);
        return u + m * (wet * comp * makeup - u);
    }

    /** Ring/AM with the family frequency; the ring product goes through a high-pass to drop the difference rumble. */
    float colorMetal (float u, float a) noexcept
    {
        const float carrier = std::cos (kTwoPi * metalPhase);
        metalPhase += metalInc;
        if (metalPhase >= 1.0f)
            metalPhase -= 1.0f;
        float bp = 0.0f, lp = 0.0f;
        const float ring = 1.41421356f * u * carrier;
        tick (metalHp, ring, bp, lp);
        const float wet = ring - metalHp.k * bp - lp;
        // equal-power blend: dry and ring products share no frequencies, so the level holds across the knob
        const float th = 0.5f * kPi * a;
        return std::cos (th) * u + std::sin (th) * wet;
    }

    /** Old DAC: 12 -> 4 bits and a 26 -> 8 kHz sample-and-hold clock. The step is relative to a fast envelope of the
        hit (instant attack, 3 ms release) and not to the 500 ms hit level: a short hit keeps its tail instead of
        falling under the last step and being cut dead. */
    float colorBits (float u, float a) noexcept
    {
        const float mag = std::fabs (u);
        bitsEnv = mag > bitsEnv ? mag : bitsEnv * bitsEnvRelease;
        const float lvl = std::max (bitsEnv, kLevelFloor);
        const float bits = kBitsMax - (kBitsMax - kBitsMin) * a;
        const float clock = kClockMaxHz * std::pow (kClockMinHz / kClockMaxHz, a);
        bitsInc = clock / sr;
        bitsPhase += bitsInc;
        if (bitsPhase >= 1.0f)
        {
            bitsPhase -= std::floor (bitsPhase);
            const float step = std::exp2 (1.0f - bits);
            bitsHeld = lvl * step * std::round (clampf (u / lvl, -1.0f, 1.0f) / step);
        }
        const float m = std::min (1.0f, 4.0f * a);
        return u + m * (bitsHeld - u);
    }

    // ---- 2 · FILTER ENV ------------------------------------------------------------------------------------
    void resetFilter() noexcept
    {
        filt.ic1 = filt.ic2 = 0.0f;
        lastCutoffHz = 0.0f;
    }

    void advanceEnvelope() noexcept
    {
        if (attacking)
        {
            env += envAttackStep;
            if (env >= 1.0f)
            {
                env = 1.0f;
                attacking = false;
            }
            return;
        }
        // decay tied to the dynamics of the voice: the square of its amplitude against the peak of this hit
        const float ratio = hitPeak > 1.0e-6f ? clampf (amp / hitPeak, 0.0f, 1.0f) : 0.0f;
        env += envFollow * (ratio * ratio - env);
        env = sanitize (env);
    }

    float processFilter (float u) noexcept
    {
        const float lpW = wLP.next();
        const float bpW = wBP.next();
        const float base = cutLog2.next();
        const float depth = envAmt.next();
        const float reso = resoSm.next();
        advanceEnvelope();

        const float cutoff = clampf (std::exp2 (base + kEnvOctaves * depth * velScale * env), 20.0f, sr * 0.45f);
        lastCutoffHz = cutoff;
        const float q = kQMin + (kQMax - kQMin) * reso * reso;
        setSvfG (filt, std::tan (kPi * cutoff / sr), q);

        float bp = 0.0f, lp = 0.0f;
        tick (filt, u, bp, lp);
        // Soft saturation of the band memory: LP keeps its warm tanh damping; BP is normalised by k = 1/Q so its
        // internal band state naturally reaches Q * hitLevel at 0 dB center gain and uses a dead-zone soft ceiling
        // scaled by Q (linear inside [-bpLim, +bpLim], smooth tanh outside) so resonance stays 0 dB and SR-invariant.
        const float lim = kBandSat * hitLevel();
        const float lpSat = lim * std::tanh (filt.ic1 / lim);
        const float bpLim = lim * std::max (1.0f, q);
        float bpSat = filt.ic1;
        if (bpSat > bpLim)
            bpSat = bpLim + bpLim * std::tanh ((bpSat - bpLim) / bpLim);
        else if (bpSat < -bpLim)
            bpSat = -bpLim - bpLim * std::tanh ((-bpSat - bpLim) / bpLim);
        filt.ic1 = lpW * lpSat + bpW * bpSat;

        const float y = lpW * lp + bpW * bp * filt.k;
        const float g = filterGate.next();
        if (filterGate.closed())
            filterOn = false;
        return u + g * (y - u);
    }

    // ---- 3 · SNAP ------------------------------------------------------------------------------------------
    void resetSnap() noexcept
    {
        for (auto& s : snapAp)
            s = {};
        snapHzCached = -1.0f;
        snapAmtCached = -1.0f;
    }

    float processSnap (float u) noexcept
    {
        const float a = snapAmt.next();
        const float hzLog = snapLog2.next();
        if (! isUnchanged (hzLog, snapHzCached) || ! isUnchanged (a, snapAmtCached))
        {
            // Every stage moves at once, its 90 degree point from fs/4 (c = 0: a plain one-sample delay) toward its
            // target, harmonic in Amount squared so the low-frequency delay grows with the square of the knob. No pole nears
            // Nyquist and the cascade is an all-pass at every setting: never a notch, never a ringing state.
            snapHzCached = hzLog;
            snapAmtCached = a;
            const float hz = std::exp2 (hzLog);
            const float invQuarter = 4.0f / sr;
            const float d = a * a; // the low half of the knob for club punch, the high half for electro / laser
            cLo = coefFor (1.0f / (d / (hz * kSnapLoRatio) + (1.0f - d) * invQuarter));
            cHi = coefFor (1.0f / (d / (hz * kSnapHiRatio) + (1.0f - d) * invQuarter));
        }

        float v = u;
        for (int i = 0; i < kSnapStages; ++i)
        {
            auto& st = snapAp[static_cast<std::size_t> (i)];
            const float c = (i & 1) == 0 ? cLo : cHi;
            const float y = sanitize (c * v + st.x1 - c * st.y1);
            st.x1 = v;
            st.y1 = y;
            v = y;
        }
        const float g = snapGate.next();
        if (snapGate.closed())
            snapOn = false;
        return u + g * (v - u);
    }

    // ---- 4 · EXCITE ----------------------------------------------------------------------------------------
    void resetExcite() noexcept
    {
        excBand.ic1 = excBand.ic2 = 0.0f;
        excHp.ic1 = excHp.ic2 = 0.0f;
        excIn = excOut = 0.0f;
        bandLevel = 0.0f;
        focusCached = -1.0f;
    }

    float processExcite (float u) noexcept
    {
        const float a = excAmt.next();
        const float fLog = focusLog2.next();
        if (! isUnchanged (fLog, focusCached))
        {
            focusCached = fLog;
            const float hz = std::exp2 (fLog);
            setSvf (excBand, hz, 0.707f);
            setSvf (excHp, hz, 0.707f);
        }

        float bp = 0.0f, lp = 0.0f;
        tick (excBand, u, bp, lp);
        const float band = u - excBand.k * bp - lp; // everything above Focus
        // the band drives the shaper at its own level, so the harmonics follow the band and not the whole hit
        const float ab = std::fabs (band);
        bandLevel = ab > bandLevel ? ab : bandLevel * bandRelease;
        const float bl = std::max (bandLevel, 0.01f * hitLevel());
        const float nb = band / bl;
        // saturated band (bounded, denser and richer in harmonics than the band itself), added in parallel
        const float e = (std::tanh (kExciteDrive * nb + kExciteBias) - exciteT0) / kExciteDrive;
        float hb = 0.0f, hl = 0.0f;
        tick (excHp, e, hb, hl);
        const float harm = bl * (e - excHp.k * hb - hl);

        const float y = u + kExciteMaxGain * a * harm;
        excIn += compCoef * (u * u - excIn);
        excOut += compCoef * (y * y - excOut);
        const float comp = clampf (std::sqrt ((excIn + 1.0e-14f) / (excOut + 1.0e-14f)), 0.125f, 1.0f);
        const float g = exciteGate.next();
        if (exciteGate.closed())
            exciteOn = false;
        return u + g * (y * comp - u);
    }

    // ---- State ---------------------------------------------------------------------------------------------
    float sr = 44100.0f;
    float trim = 1.0f, invTrim = 1.0f;
    SculptSettings settings {};
    bool active = false, colorOn = false, filterOn = false, snapOn = false, exciteOn = false;

    float level = 0.0f, amp = 0.0f, hitPeak = 0.0f;
    float levelRelease = 0.9999f, ampAttack = 0.5f, ampRelease = 0.01f;

    SmoothParam colorAmt;
    std::array<SmoothParam, kSculptColorModes> modeW;
    float subCoef = 0.01f, sub1 = 0.0f, sub2 = 0.0f;
    float compCoef = 0.001f, foldIn = 0.0f, foldWet = 0.0f;
    float metalHz = 35.0f, metalInc = 0.0f, metalPhase = 0.0f;
    Svf metalHp;
    float bitsPhase = 1.0f, bitsHeld = 0.0f, bitsEnv = 0.0f, bitsEnvRelease = 0.99f, bitsInc = 0.0f;

    SmoothParam wLP, wBP, cutLog2, envAmt, resoSm;
    Svf filt;
    float env = 0.0f, envFollow = 0.01f, envAttackStep = 0.02f, velScale = 1.0f;
    bool attacking = false;
    float lastCutoffHz = 0.0f;

    SmoothParam snapAmt, snapLog2;
    std::array<AllPass1, kSnapStages> snapAp {};
    float snapHzCached = -1.0f, snapAmtCached = -1.0f, cLo = 0.0f, cHi = 0.0f;
    Gate colorGate, filterGate, snapGate, exciteGate;

    SmoothParam excAmt, focusLog2;
    Svf excBand, excHp;
    float excIn = 0.0f, excOut = 0.0f, focusCached = -1.0f;
    float exciteT0 = 0.0f, bandLevel = 0.0f, bandRelease = 0.999f;
};

} // namespace reza::dsp
