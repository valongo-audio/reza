#pragma once

// Fixed-size polyphonic/monophonic voice pool with click-free stealing, rapid-roll ducking,
// continuous analog retriggering, and sympathetic excitation slot claiming.
// Pure C++17, zero JUCE dependency, zero allocations.

#include "../RezaParams.h"
#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "VoiceContract.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <type_traits>
#include <utility>

#if defined(_MSC_VER)
#include <intrin.h> // _BitScanForward
#endif

namespace reza::dsp
{

// Index of the lowest bit set; mask is never 0.
inline int lowestSetBit (std::uint32_t mask) noexcept
{
#if defined(_MSC_VER)
    unsigned long index = 0;
    _BitScanForward (&index, mask);
    return static_cast<int> (index);
#else
    return __builtin_ctz (mask);
#endif
}

template <typename VoiceT, int kPolyVoices = 2, int kSlots = kPolyVoices + 1>
struct VoicePool
{
    static_assert (VoiceContractCheck<VoiceT>::value);
    static_assert (kSlots > 0 && kSlots <= 32);
    static constexpr int kPoly = kPolyVoices;
    static constexpr int kNumSlots = kSlots; // kPoly overlapping voices + spare slots for click-free voice-steal fade-out
    std::uint32_t activeMask = 0u;
    int samplesSinceLastTrigger = 1000000;
    std::array<VoiceT, kNumSlots> voices;
    std::array<float, kNumSlots> fadeGain {};
    std::array<float, kNumSlots> fadeStep {};
    std::array<float, kNumSlots> overlapTrim {};
    std::array<float, kNumSlots> overlapTarget {};
    std::array<float, kNumSlots> overlapStep {};
    std::array<float, kNumSlots> tuneOffsetSt {};
    std::array<BendGlide, kNumSlots> bend {};
    int bendFollower = -1;      // only the latest hit tracks the wheel; the others hold their bend
    double bendCoeff = 0.0045;  // recomputed in prepare
    std::array<Model, kNumSlots> slotModel {};
    std::array<bool, kNumSlots> fading {};
    std::array<std::uint32_t, kNumSlots> hitOrder {};
    std::uint32_t hitCounter = 0u;
    float overlapRampSamples = 529.2f; // 12 ms smooth overlap trim ramp (recomputed in prepare)

    void prepare (double sr, std::uint32_t baseSeed) noexcept
    {
        const double safeSr = sr > 1000.0 ? sr : 44100.0;
        overlapRampSamples = std::max (1.0f, static_cast<float> (safeSr) * 0.012f); // 12 ms smooth ramp
        bendCoeff = BendGlide::coeffFor (safeSr);
        for (int i = 0; i < kNumSlots; ++i)
            voices[static_cast<std::size_t> (i)].prepare (safeSr, baseSeed + static_cast<std::uint32_t> (i));
        reset();
    }

    void reset() noexcept
    {
        for (int i = 0; i < kNumSlots; ++i)
        {
            const auto idx = static_cast<std::size_t> (i);
            voices[idx].reset();
            fadeGain[idx] = 1.0f;
            fadeStep[idx] = 0.0f;
            overlapTrim[idx] = 1.0f;
            overlapTarget[idx] = 1.0f;
            overlapStep[idx] = 0.0f;
            tuneOffsetSt[idx] = 0.0f;
            bend[idx].snap (0.0f);
            slotModel[idx] = Model::MClub;
            fading[idx] = false;
            hitOrder[idx] = 0u;
        }
        activeMask = 0u;
        samplesSinceLastTrigger = 1000000;
        hitCounter = 0u;
        bendFollower = -1;
    }

    void trigger (float vel01,
                  const VoiceControl& ctrl,
                  bool monoCrossfade,
                  float monoFadeSamps,
                  float stealFadeSamps,
                  int rapidRollThreshSamps,
                  float rapidOverlapDuck,
                  float hitTuneOffsetSt = 0.0f,
                  bool continuousRetrigger = false,
                  float bendTargetSt = 0.0f) noexcept
    {
        const bool isRapidRoll = (samplesSinceLastTrigger < rapidRollThreshSamps);
        samplesSinceLastTrigger = 0;

        // Continuous analog in-place re-charge for Kick and analog Snare/Tom/Conga (isAnalogRetriggerModel).
        // Re-excites the active tonal body oscillator without phase reset, comb filtering, or 2 ms sub cut,
        // while different chromatic pitches (different hitTuneOffsetSt) still allocate independent polyphonic slots.
        if (continuousRetrigger)
        {
            int inPlaceSlot = -1;
            for (int i = 0; i < kNumSlots; ++i)
            {
                const auto idx = static_cast<std::size_t> (i);
                if (voices[idx].isActive()
                    && ! fading[idx]
                    && slotModel[idx] == ctrl.model
                    && std::fabs (tuneOffsetSt[idx] - hitTuneOffsetSt) < 1.0e-4f)
                {
                    inPlaceSlot = i;
                    break;
                }
            }

            if (inPlaceSlot >= 0)
            {
                const auto cIdx = static_cast<std::size_t> (inPlaceSlot);
                fadeGain[cIdx] = 1.0f;
                fadeStep[cIdx] = 0.0f;
                overlapTrim[cIdx] = 1.0f;
                overlapTarget[cIdx] = 1.0f;
                overlapStep[cIdx] = 0.0f;
                fading[cIdx] = false;
                hitOrder[cIdx] = ++hitCounter;
                startVoice (inPlaceSlot, vel01, ctrl, bendTargetSt);
                if (voices[cIdx].isActive())
                    activeMask |= (1u << inPlaceSlot);
                return;
            }
        }

        // Count currently active non-fading voices and choose target slot.
        int chosen = -1;
        for (int i = 0; i < kNumSlots; ++i)
        {
            if (! voices[static_cast<std::size_t> (i)].isActive())
            {
                chosen = i;
                break;
            }
        }

        if (chosen < 0)
        {
            // All slots active: pick the one already furthest along in fading, or oldest hitOrder.
            int best = 0;
            for (int i = 1; i < kNumSlots; ++i)
            {
                const auto bi = static_cast<std::size_t> (best);
                const auto ii = static_cast<std::size_t> (i);
                if (fading[ii] && ! fading[bi])
                    best = i;
                else if (fading[ii] && fading[bi] && fadeGain[ii] < fadeGain[bi])
                    best = i;
                else if (! fading[ii] && ! fading[bi] && hitOrder[ii] < hitOrder[bi])
                    best = i;
            }
            chosen = best;
        }

        if (monoCrossfade)
        {
            // Monophonic policy (Closed Hat, Shaker, or Kick model switch): fade out other active sub-voices in 2 ms.
            for (int i = 0; i < kNumSlots; ++i)
            {
                if (i != chosen && voices[static_cast<std::size_t> (i)].isActive())
                    startFadeOut (i, monoFadeSamps);
            }
        }
        else
        {
            // Polyphonic overlap policy with smooth steal fade-out and 1/32 tail ducking.
            int oldestActive = -1;
            int nonFadingCount = 0;
            for (int i = 0; i < kNumSlots; ++i)
            {
                const auto idx = static_cast<std::size_t> (i);
                if (i != chosen && voices[idx].isActive() && ! fading[idx])
                {
                    ++nonFadingCount;
                    if (oldestActive < 0 || hitOrder[idx] < hitOrder[static_cast<std::size_t> (oldestActive)])
                        oldestActive = i;
                }
            }

            // If kPoly non-fading voices are already sounding, smoothly fade out the oldest.
            if (nonFadingCount >= kPoly && oldestActive >= 0)
                startFadeOut (oldestActive, stealFadeSamps);

            // In rapid rolls, smoothly ramp down remaining overlapping tail over ~12 ms
            // so the new transient cuts through cleanly without 1-sample amplitude steps/clicks.
            for (int i = 0; i < kNumSlots; ++i)
            {
                const auto idx = static_cast<std::size_t> (i);
                if (i != chosen && voices[idx].isActive() && ! fading[idx])
                {
                    const float factor = isRapidRoll ? rapidOverlapDuck : 0.78f;
                    overlapTarget[idx] = std::max (0.05f, overlapTarget[idx] * factor);
                    if (overlapTrim[idx] > overlapTarget[idx])
                        overlapStep[idx] = (overlapTrim[idx] - overlapTarget[idx]) / overlapRampSamples;
                }
            }
        }

        const auto cIdx = static_cast<std::size_t> (chosen);
        fadeGain[cIdx] = 1.0f;
        fadeStep[cIdx] = 0.0f;
        overlapTrim[cIdx] = 1.0f;
        overlapTarget[cIdx] = 1.0f;
        overlapStep[cIdx] = 0.0f;
        tuneOffsetSt[cIdx] = hitTuneOffsetSt;
        slotModel[cIdx] = ctrl.model;
        fading[cIdx] = false;
        hitOrder[cIdx] = ++hitCounter;
        startVoice (chosen, vel01, ctrl, bendTargetSt);
        if (voices[cIdx].isActive())
            activeMask |= (1u << chosen);
    }

    void chokeAll (float fadeSamples) noexcept
    {
        if (activeMask == 0u)
            return;
        for (int i = 0; i < kNumSlots; ++i)
        {
            const std::uint32_t bit = 1u << i;
            if ((activeMask & bit) != 0u && voices[static_cast<std::size_t> (i)].isActive())
                startFadeOut (i, fadeSamples);
        }
    }

    /** Adds the samples a sleeping slot did not process, so roll detection sees the same gap. */
    void skipIdleSamples (int numSamples) noexcept
    {
        if (numSamples > 0)
            samplesSinceLastTrigger = std::min (1000000, samplesSinceLastTrigger + std::min (numSamples, 1000000));
    }

    float process (const VoiceControl& ctrl, float bendTargetSt = 0.0f) noexcept
    {
        if (samplesSinceLastTrigger < 1000000)
            ++samplesSinceLastTrigger;

        std::uint32_t mask = activeMask;
        if (mask == 0u)
            return 0.0f;

        float sum = 0.0f;
        while (mask != 0u)
        {
            const int i = lowestSetBit (mask);
            const std::uint32_t bit = 1u << i;
            mask &= ~bit;

            const auto idx = static_cast<std::size_t> (i);
            if (! voices[idx].isActive())
            {
                activeMask &= ~bit;
                continue;
            }

            if (i == bendFollower)
                bend[idx].step (bendTargetSt, bendCoeff);

            float rawSample = 0.0f;
            const float offsetSt = pitchOffsetSt (idx);
            if (std::fabs (offsetSt) > 1.0e-5f)
            {
                VoiceControl modCtrl = ctrl;
                modCtrl.tuneSt = clampf (ctrl.tuneSt + offsetSt, -24.0f, 24.0f);
                modCtrl.chromaticSt = offsetSt;
                rawSample = voices[idx].process (modCtrl);
            }
            else
            {
                rawSample = voices[idx].process (ctrl);
            }
            if (overlapTrim[idx] > overlapTarget[idx])
            {
                overlapTrim[idx] -= overlapStep[idx];
                if (overlapTrim[idx] <= overlapTarget[idx])
                {
                    overlapTrim[idx] = overlapTarget[idx];
                    overlapStep[idx] = 0.0f;
                }
            }
            float s = rawSample * overlapTrim[idx];
            if (fading[idx])
            {
                s *= fadeGain[idx];
                fadeGain[idx] -= fadeStep[idx];
                if (fadeGain[idx] <= 0.0f)
                {
                    fadeGain[idx] = 0.0f;
                    fadeStep[idx] = 0.0f;
                    fading[idx] = false;
                    voices[idx].reset();
                    activeMask &= ~bit;
                }
            }
            else if (! voices[idx].isActive())
            {
                activeMask &= ~bit;
            }
            sum += s;
        }
        return sum;
    }

    /**
     * Returns a voice slot to excite sympathetically (e.g., Snare Buzz):
     * 1. First already-active non-fading slot if present.
     * 2. Otherwise the first inactive slot, with its pool state cleanly reset for the given model
     *    so any fading/choked slots continue fading out undisturbed.
     * 3. If all slots are active and fading out, returns nullptr so no fading voice is revived
     *    or cut with a gain-reset discontinuity.
     * Claiming an inactive slot counts as a new hit for the wheel; an active one keeps its bend.
     */
    VoiceT* claimForExcite (Model model, float bendTargetSt = 0.0f, bool* claimedFreeSlot = nullptr) noexcept
    {
        for (int i = 0; i < kNumSlots; ++i)
        {
            const auto idx = static_cast<std::size_t> (i);
            if (voices[idx].isActive() && ! fading[idx])
            {
                activeMask |= (1u << i);
                return &voices[idx];
            }
        }

        for (int i = 0; i < kNumSlots; ++i)
        {
            const auto idx = static_cast<std::size_t> (i);
            if (! voices[idx].isActive())
            {
                fadeGain[idx] = 1.0f;
                fadeStep[idx] = 0.0f;
                overlapTrim[idx] = 1.0f;
                overlapTarget[idx] = 1.0f;
                overlapStep[idx] = 0.0f;
                tuneOffsetSt[idx] = 0.0f;
                bend[idx].snap (bendTargetSt);
                bendFollower = i;
                if (claimedFreeSlot != nullptr)
                    *claimedFreeSlot = true;
                slotModel[idx] = model;
                fading[idx] = false;
                activeMask |= (1u << i);
                return &voices[idx];
            }
        }

        return nullptr;
    }

private:
    /** Chromatic note offset plus bend, added before each voice's Tune law. */
    float pitchOffsetSt (std::size_t idx) const noexcept { return tuneOffsetSt[idx] + bend[idx].value(); }

    /** Triggers sub-voice i as the new wheel follower, starting on the target with no transition. */
    void startVoice (int i, float vel01, const VoiceControl& ctrl, float bendTargetSt) noexcept
    {
        const auto idx = static_cast<std::size_t> (i);
        bend[idx].snap (bendTargetSt);
        bendFollower = i;

        const float offsetSt = pitchOffsetSt (idx);
        if (std::fabs (offsetSt) > 1.0e-5f)
        {
            VoiceControl modCtrl = ctrl;
            modCtrl.tuneSt = clampf (ctrl.tuneSt + offsetSt, -24.0f, 24.0f);
                modCtrl.chromaticSt = offsetSt;
            voices[idx].trigger (vel01, modCtrl);
        }
        else
        {
            voices[idx].trigger (vel01, ctrl);
        }
    }

    void startFadeOut (int idxInt, float fadeSamples) noexcept
    {
        const auto idx = static_cast<std::size_t> (idxInt);
        const float samples = std::max (1.0f, fadeSamples);
        const float step = fadeGain[idx] / samples;
        if (! fading[idx] || step > fadeStep[idx])
            fadeStep[idx] = step;
        fading[idx] = true;
    }
};

} // namespace reza::dsp
