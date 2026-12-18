#pragma once

// Internal Kick -> Room sidechain for Reza: ducks only the Space / Room return while the kick plays.
//   Detector (log domain): peak of the summed Kick-family channel outputs (post channel strip, pre Room) in dBFS.
//   Automatic depth: the target reduction grows with that level, from 0 dB at -30 dBFS to the full depth at -12 dBFS,
//   and the full depth is Room Duck x 15 dB. The reduction (in dB) is smoothed with a ~2 ms attack and a ~120 ms
//   release, so the room dips on the kick's attack and swells back as the kick decays. Duck = 0 (after its 10 ms smoothing settles) is an exact bypass: the return
//   is left untouched and the detector sleeps (zero CPU).
// Pure C++17, zero JUCE dependency, zero allocations, zero locks.

#include "DspPrimitives.h"

#include <algorithm>
#include <cmath>

namespace reza::dsp
{

class RoomDuck
{
public:
    static constexpr float kMaxDepthDb  = 15.0f;  // reduction at Room Duck 100 % with a full-level kick
    static constexpr float kFloorDb     = -30.0f; // kick level where the ducking starts
    static constexpr float kFullDb      = -12.0f; // kick level that reaches the full depth
    static constexpr float kAttackMs    = 2.0f;
    static constexpr float kReleaseMs   = 120.0f;
    static constexpr float kDuckSmoothMs = 10.0f;

    RoomDuck() noexcept { prepare (44100.0); }

    void prepare (double sr) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        const float fs = static_cast<float> (sampleRate);
        attackCoeff = 1.0f - std::exp (-1.0f / std::max (1.0f, fs * kAttackMs * 0.001f));
        releaseCoeff = 1.0f - std::exp (-1.0f / std::max (1.0f, fs * kReleaseMs * 0.001f));
        duckSmooth.prepare (sampleRate, kDuckSmoothMs);
        reset();
    }

    void reset() noexcept
    {
        duckSmooth.snap (0.0f);
        grDb = 0.0f;
        lastGain = 1.0f;
    }

    /**
     * Applies the ducking gain to the room return in place.
     * kickL/kickR: summed Kick-family channel outputs for this sample. duck01: Room Duck 0..1.
     */
    void process (float kickL, float kickR, float duck01, float& roomL, float& roomR) noexcept
    {
        const float target = clampf (sanitize (duck01), 0.0f, 1.0f);
        duckSmooth.setTarget (target);
        float duck = duckSmooth.next();
        if (target <= 0.0f && duck < 1.0e-4f) // 1e-4 of 15 dB is inaudible: finish the fade-out into the exact bypass
        {
            duckSmooth.snap (0.0f);
            duck = 0.0f;
        }

        if (duck <= 0.0f)
        {
            // Exact bypass: the return passes untouched and the detector rests.
            grDb = 0.0f;
            lastGain = 1.0f;
            return;
        }

        const float peak = std::max (std::fabs (sanitize (kickL)), std::fabs (sanitize (kickR)));
        const float levelDb = peak > 1.0e-5f ? 20.0f * std::log10 (peak) : -100.0f;
        const float amount01 = clampf ((levelDb - kFloorDb) / (kFullDb - kFloorDb), 0.0f, 1.0f);
        const float targetDb = duck * kMaxDepthDb * amount01;

        grDb += (targetDb > grDb ? attackCoeff : releaseCoeff) * (targetDb - grDb);
        if (grDb < 1.0e-6f)
            grDb = 0.0f;

        const float gain = grDb > 0.0f ? std::pow (10.0f, -grDb * 0.05f) : 1.0f;
        lastGain = gain;

        roomL = sanitize (roomL * gain);
        roomR = sanitize (roomR * gain);
    }

    /** Gain applied on the last processed sample (1 = no ducking). Audio thread / tests only. */
    float currentGain() const noexcept { return lastGain; }

private:
    double sampleRate = 44100.0;
    float attackCoeff = 0.01f;
    float releaseCoeff = 0.0002f;
    float grDb = 0.0f; // smoothed reduction, dB >= 0
    float lastGain = 1.0f;
    SmoothParam duckSmooth;
};

} // namespace reza::dsp
