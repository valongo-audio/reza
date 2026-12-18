#pragma once

// Musical bounded Smart Randomizer ("Dice") with per-voice Lock and single-step Undo for Reza; SCULPT by
// family.
// Pure C++17 (zero JUCE dependency, message-thread / non-realtime use only).

#include "RezaParams.h"
#include "RezaSynUi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace reza
{

/** Engines the dice picks from: all five. On SYN, Tune and syn_mod follow the ranges of the slot profile. */
inline constexpr int kDiceModels = kNumModels;
static_assert (kDiceModels >= 1 && kDiceModels <= kNumModels);

/**
 * Musical bounded kit & per-voice randomizer with individual voice locks and Undo support.
 * Preserves mix/routing invariants (Volume, Pan, Mute, Solo, MIDI notes, Choke, Direct Outs, Sample Layer) and the
 * channel strip (EQ, Comp). SCULPT is redrawn: off on most voices, a few blocks within family ranges on the rest.
 */
class SmartRandomizer
{
public:
    struct VoiceBounds
    {
        float tuneMin;
        float tuneMax;
        float decayMin;
        float decayMax;
        float toneMin;
        float toneMax;
        float punchMin;
        float punchMax;
        float driveMin;
        float driveMax;
    };

    static constexpr VoiceBounds boundsForVoice (int voiceIndex) noexcept
    {
        switch (voiceIndex)
        {
            case 0:  return { -4.0f,  3.0f, 32.0f, 84.0f, 25.0f, 80.0f, 40.0f, 90.0f, 0.0f, 48.0f }; // Kick A
            case 1:  return { -4.0f,  4.5f, 26.0f, 70.0f, 30.0f, 85.0f, 40.0f, 88.0f, 0.0f, 44.0f }; // Snare A
            case 2:  return { -3.5f,  4.0f, 25.0f, 68.0f, 30.0f, 82.0f, 38.0f, 86.0f, 0.0f, 40.0f }; // Clap
            case 3:  return { -5.0f,  5.0f, 16.0f, 50.0f, 30.0f, 85.0f, 35.0f, 80.0f, 0.0f, 36.0f }; // Closed Hat
            case 4:  return { -5.0f,  5.0f, 40.0f, 82.0f, 30.0f, 85.0f, 35.0f, 80.0f, 0.0f, 36.0f }; // Open Hat
            case 5:  return { -5.0f,  5.0f, 32.0f, 74.0f, 28.0f, 80.0f, 38.0f, 84.0f, 0.0f, 40.0f }; // Low Tom
            case 6:  return { -5.0f,  5.0f, 20.0f, 64.0f, 32.0f, 85.0f, 40.0f, 86.0f, 0.0f, 38.0f }; // Rimshot
            case 7:  return { -5.0f,  5.0f, 42.0f, 86.0f, 32.0f, 85.0f, 35.0f, 78.0f, 0.0f, 34.0f }; // Crash
            case 8:  return { -4.5f,  2.5f, 34.0f, 86.0f, 25.0f, 80.0f, 40.0f, 90.0f, 0.0f, 48.0f }; // Kick B
            case 9:  return { -4.0f,  4.5f, 24.0f, 68.0f, 30.0f, 85.0f, 40.0f, 88.0f, 0.0f, 44.0f }; // Snare B
            case 10: return { -5.0f,  5.0f, 30.0f, 72.0f, 28.0f, 82.0f, 38.0f, 84.0f, 0.0f, 40.0f }; // High Tom
            case 11: return { -5.0f,  5.0f, 30.0f, 72.0f, 30.0f, 80.0f, 36.0f, 82.0f, 0.0f, 36.0f }; // Conga
            case 12: return { -5.0f,  5.0f, 22.0f, 64.0f, 34.0f, 84.0f, 38.0f, 82.0f, 0.0f, 38.0f }; // Cowbell
            case 13: return { -5.0f,  5.0f, 40.0f, 84.0f, 34.0f, 84.0f, 35.0f, 78.0f, 0.0f, 34.0f }; // Ride
            case 14: return { -5.0f,  5.0f, 20.0f, 58.0f, 32.0f, 85.0f, 35.0f, 76.0f, 0.0f, 32.0f }; // Shaker
            case 15: return { -5.0f,  5.0f, 31.0f, 73.0f, 28.0f, 81.0f, 38.0f, 84.0f, 0.0f, 40.0f }; // Mid Tom
            default: return { -4.0f,  4.0f, 30.0f, 75.0f, 30.0f, 80.0f, 40.0f, 85.0f, 0.0f, 40.0f };
        }
    }

    /** A closed range of one SCULPT knob, in plugin units (% or Hz). `hi <= 0` means "never". */
    struct SculptRange
    {
        float lo;
        float hi;
    };

    /**
     * SCULPT on the dice: per family, how often the layer is turned on and, once on, how often each
     * block takes part and within which range. Ranges stay in the musical zone of the SCULPT archetypes (club Snap <= 45 %, no
     * self-resonant filter) and Bits stays <= 30-40 % on decaying metals, where higher values cut the tail (cliff).
     */
    struct SculptBounds
    {
        float pOn;                            // probability that the voice gets any SCULPT at all
        float pColor;                         // once on: probability of each block
        std::array<SculptRange, 4> color;     // Amount per mode: Sub, Fold, Metal, Bits (hi 0 = mode never drawn)
        float pFilter;
        int filterMode;                       // 1 = LP, 2 = BP
        SculptRange cutoff, env, reso;
        float pSnap;
        SculptRange snap, snapFreq;
        float pExcite;
        SculptRange excite, focus;
    };

    static constexpr SculptBounds sculptBoundsForVoice (int voiceIndex) noexcept
    {
        constexpr SculptRange no { 0.0f, 0.0f };
        switch (voiceIndex)
        {
            case 0: case 8: // Kicks: weight and club punch
                return { 0.50f, 0.70f, {{ { 15, 40 }, { 10, 30 }, no, no }},
                         0.15f, 1, { 400, 1500 }, { 20, 60 }, { 10, 45 },
                         0.60f, { 20, 40 }, { 250, 400 }, 0.40f, { 10, 30 }, { 900, 2000 } };
            case 1: case 9: // Snares
                return { 0.45f, 0.50f, {{ no, { 10, 30 }, { 15, 45 }, { 15, 35 } }},
                         0.20f, 2, { 900, 2500 }, { 10, 45 }, { 10, 45 },
                         0.50f, { 15, 40 }, { 400, 700 }, 0.60f, { 15, 40 }, { 1500, 3500 } };
            case 2: // Clap
                return { 0.40f, 0.35f, {{ no, { 10, 25 }, no, { 15, 35 } }},
                         0.15f, 2, { 1000, 2500 }, { 0, 35 }, { 10, 35 },
                         0.50f, { 15, 35 }, { 450, 700 }, 0.60f, { 15, 35 }, { 2000, 3500 } };
            case 3: // Closed Hat: Bits <= 30 % (from ~40 % the short tail is cut, cliff)
                return { 0.35f, 0.40f, {{ no, no, { 15, 40 }, { 10, 30 } }},
                         0.15f, 1, { 5000, 12000 }, { 0, 30 }, { 10, 30 },
                         0.00f, no, no, 0.70f, { 15, 35 }, { 4000, 6000 } };
            case 4: // Open Hat
                return { 0.35f, 0.40f, {{ no, no, { 15, 40 }, { 10, 40 } }},
                         0.15f, 1, { 5000, 12000 }, { 0, 30 }, { 10, 30 },
                         0.00f, no, no, 0.70f, { 15, 35 }, { 4000, 6000 } };
            case 5: case 10: case 15: // Toms: the acid zone
                return { 0.45f, 0.50f, {{ { 10, 30 }, { 15, 35 }, no, no }},
                         0.35f, 1, { 400, 1500 }, { 20, 65 }, { 20, 60 },
                         0.40f, { 15, 35 }, { 300, 500 }, 0.30f, { 10, 25 }, { 1000, 2000 } };
            case 6: // Rimshot
                return { 0.35f, 0.40f, {{ no, no, { 15, 40 }, { 15, 35 } }},
                         0.20f, 1, { 1200, 3500 }, { 10, 40 }, { 10, 40 },
                         0.40f, { 15, 40 }, { 500, 800 }, 0.50f, { 15, 35 }, { 2000, 3500 } };
            case 7: case 13: // Crash, Ride
                return { 0.30f, 0.50f, {{ no, no, { 15, 40 }, { 15, 40 } }},
                         0.00f, 1, no, no, no,
                         0.00f, no, no, 0.70f, { 15, 35 }, { 4000, 6000 } };
            case 11: // Conga
                return { 0.40f, 0.40f, {{ { 10, 25 }, { 10, 30 }, no, no }},
                         0.35f, 2, { 600, 1500 }, { 20, 60 }, { 20, 60 },
                         0.30f, { 15, 35 }, { 350, 600 }, 0.30f, { 10, 25 }, { 800, 1600 } };
            case 12: // Cowbell
                return { 0.40f, 0.60f, {{ no, { 10, 30 }, { 20, 55 }, no }},
                         0.20f, 2, { 800, 2000 }, { 10, 40 }, { 10, 40 },
                         0.00f, no, no, 0.50f, { 15, 40 }, { 2000, 3500 } };
            case 14: // Shaker
                return { 0.35f, 0.40f, {{ no, no, no, { 10, 35 } }},
                         0.20f, 1, { 3000, 10000 }, { 0, 25 }, { 10, 30 },
                         0.00f, no, no, 0.60f, { 15, 35 }, { 4500, 6000 } };
            default:
                return { 0.0f, 0.0f, {{ no, no, no, no }}, 0.0f, 1, no, no, no, 0.0f, no, no, 0.0f, no, no };
        }
    }

    bool isVoiceLocked (int voiceIndex) const noexcept
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return false;
        return locked[static_cast<std::size_t> (voiceIndex)];
    }

    void setVoiceLocked (int voiceIndex, bool shouldLock) noexcept
    {
        if (voiceIndex >= 0 && voiceIndex < kNumVoices)
            locked[static_cast<std::size_t> (voiceIndex)] = shouldLock;
    }

    void toggleVoiceLock (int voiceIndex) noexcept
    {
        if (voiceIndex >= 0 && voiceIndex < kNumVoices)
            locked[static_cast<std::size_t> (voiceIndex)] = ! locked[static_cast<std::size_t> (voiceIndex)];
    }

    void clearAllLocks() noexcept
    {
        locked.fill (false);
    }

    int countLockedVoices() const noexcept
    {
        int n = 0;
        for (bool b : locked)
            if (b) ++n;
        return n;
    }

    bool canUndo() const noexcept { return hasUndo; }

    void clearUndo() noexcept { hasUndo = false; }

    /** Restores the exact snapshot and kit name saved right before the previous randomize operation. */
    bool undo (KitSnapshot& outSnap, std::string& outKitName)
    {
        if (! hasUndo)
            return false;
        outSnap = undoSnapshot;
        outKitName = undoKitName;
        hasUndo = false;
        return true;
    }

    /**
     * Randomizes a single voice within musical bounds, saving Undo first.
     * If respectLock is true and the voice is locked, returns false leaving snap untouched.
     */
    bool randomizeVoice (KitSnapshot& snap,
                         const std::string& currentKitName,
                         int voiceIndex,
                         std::uint32_t seed,
                         bool respectLock = true)
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return false;
        if (respectLock && isVoiceLocked (voiceIndex))
            return false;

        saveUndoPoint (snap, currentKitName);

        Rng rng (seed == 0u ? nextAutoSeed() : seed);
        const int chosenModel = rng.nextInt (0, kDiceModels - 1);
        randomizeVoiceParams (snap, voiceIndex, chosenModel, rng);
        return true;
    }

    /**
     * Randomizes all unlocked voices in the kit (plus optional subtle Drum Buss polish), saving Undo first.
     * Locked voices remain bit-for-bit untouched. Returns false if all 16 voices are locked.
     */
    bool randomizeKit (KitSnapshot& snap,
                       const std::string& currentKitName,
                       std::uint32_t seed,
                       bool randomizeMaster = true)
    {
        bool anyUnlocked = false;
        for (int v = 0; v < kNumVoices; ++v)
        {
            if (! isVoiceLocked (v))
            {
                anyUnlocked = true;
                break;
            }
        }
        if (! anyUnlocked)
            return false;

        saveUndoPoint (snap, currentKitName);

        Rng rng (seed == 0u ? nextAutoSeed() : seed);

        // Pick a cohesive palette of 2 or 3 complementary engines for the kit so it sounds curated
        const int paletteSize = rng.nextInt (2, 3);
        std::array<int, 3> palette {};
        for (int i = 0; i < paletteSize; ++i)
            palette[static_cast<std::size_t> (i)] = rng.nextInt (0, kDiceModels - 1);

        for (int v = 0; v < kNumVoices; ++v)
        {
            if (isVoiceLocked (v))
                continue;
            const int chosenModel = palette[static_cast<std::size_t> (rng.nextInt (0, paletteSize - 1))];
            randomizeVoiceParams (snap, v, chosenModel, rng);
        }

        if (randomizeMaster)
        {
            snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Glue))]       = round1 (rng.nextFloat (15.0f, 45.0f));
            snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Drive))]      = round1 (rng.nextFloat (10.0f, 44.0f));
            snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::DriveMode))]  = static_cast<float> (rng.nextInt (0, kNumMasterDriveModes - 1));
            snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Transients))] = round1 (rng.nextFloat (-22.0f, 28.0f));
            snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Boom))]       = round1 (rng.nextFloat (0.0f, 26.0f));
            snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Tilt))]       = round1 (rng.nextFloat (-16.0f, 16.0f));
            // Preserve Output, Mix, SoftClip, and Humanize so user monitoring/level stays predictable
        }

        return true;
    }

    /** Generates a fresh non-zero pseudo-random seed for interactive UI clicks. */
    std::uint32_t nextAutoSeed() noexcept
    {
        autoSeedState += 0x9e3779b9u;
        std::uint32_t z = autoSeedState;
        z = (z ^ (z >> 16)) * 0x85ebca6bu;
        z = (z ^ (z >> 13)) * 0xc2b2ae35u;
        z = z ^ (z >> 16);
        return z == 0u ? 0x2468ace1u : z;
    }

private:
    struct Rng
    {
        std::uint32_t state = 0x13579bdfu;

        explicit Rng (std::uint32_t s) noexcept : state (s == 0u ? 0x13579bdfu : s) {}

        std::uint32_t nextU32() noexcept
        {
            state += 0x9e3779b9u;
            std::uint32_t z = state;
            z = (z ^ (z >> 16)) * 0x85ebca6bu;
            z = (z ^ (z >> 13)) * 0xc2b2ae35u;
            return z ^ (z >> 16);
        }

        float nextUnit() noexcept
        {
            return static_cast<float> (nextU32() >> 8) * (1.0f / 16777216.0f);
        }

        float nextFloat (float lo, float hi) noexcept
        {
            return lo + nextUnit() * (hi - lo);
        }

        int nextInt (int lo, int hi) noexcept
        {
            if (hi <= lo)
                return lo;
            const std::uint32_t span = static_cast<std::uint32_t> (hi - lo + 1);
            return lo + static_cast<int> (nextU32() % span);
        }
    };

    static float round1 (float x) noexcept
    {
        return std::round (x * 10.0f) * 0.1f;
    }

    static float roundHalf (float x) noexcept
    {
        return std::round (x * 2.0f) * 0.5f;
    }

    void saveUndoPoint (const KitSnapshot& snap, const std::string& kitName)
    {
        undoSnapshot = snap;
        undoKitName = kitName;
        hasUndo = true;
    }

    static void randomizeVoiceParams (KitSnapshot& snap, int v, int chosenModel, Rng& rng) noexcept
    {
        const auto b = boundsForVoice (v);
        const auto setV = [&] (VoiceParam p, float val)
        {
            const int idx = voiceParamIndex (v, p);
            const auto& d = paramDescAt (idx);
            snap.values[static_cast<std::size_t> (idx)] = std::clamp (val, d.minVal, d.maxVal);
        };

        if constexpr (kHasModelParam)
            setV (VoiceParam::Model, static_cast<float> (chosenModel));
        else
            (void) chosenModel;
        const bool isSyn = static_cast<Model> (chosenModel) == Model::MReza;
        const auto& synProfile = synui::profileForSlot (v);
        const float tuneRange = synProfile.diceTuneSt;
        setV (VoiceParam::Tune,  roundHalf (isSyn ? rng.nextFloat (-tuneRange, tuneRange) : rng.nextFloat (b.tuneMin, b.tuneMax)));
        setV (VoiceParam::Decay, round1 (rng.nextFloat (b.decayMin, b.decayMax)));
        setV (VoiceParam::Tone,  round1 (rng.nextFloat (b.toneMin,  b.toneMax)));
        setV (VoiceParam::Punch, round1 (rng.nextFloat (b.punchMin, b.punchMax)));
        setV (VoiceParam::Drive, round1 (rng.nextFloat (b.driveMin, b.driveMax)));

        // Keep DJ Filter neutral ~55% of the time; otherwise gentle sculpting (-26..+26%)
        const float filterVal = (rng.nextUnit() < 0.55f) ? 0.0f : round1 (rng.nextFloat (-26.0f, 26.0f));
        setV (VoiceParam::Filter, filterVal);

        // Subtle bounded Gear variation (never extreme)
        setV (VoiceParam::GearPitchDepth, round1 (rng.nextFloat (70.0f, 140.0f)));
        setV (VoiceParam::GearPitchTime,  round1 (rng.nextFloat (70.0f, 140.0f)));
        setV (VoiceParam::GearBodyNoise,  round1 (rng.nextFloat (-35.0f, 35.0f)));
        setV (VoiceParam::GearVelCurve,   round1 (rng.nextFloat (-30.0f, 30.0f)));

        if (isSyn) // after every draw of the four classic engines, so the sequence of the other engines is unchanged
        {
            float total = 0.0f;
            for (std::size_t i = 0; i < 4; ++i)
                total += std::max (0.0f, synProfile.diceModeWeights[i]);
            float pick = rng.nextUnit() * total;
            int mod = 0;
            for (std::size_t i = 0; i < 4; ++i)
            {
                pick -= std::max (0.0f, synProfile.diceModeWeights[i]);
                if (pick < 0.0f)
                {
                    mod = static_cast<int> (i);
                    break;
                }
                if (synProfile.diceModeWeights[i] > 0.0f)
                    mod = static_cast<int> (i);
            }
            setV (VoiceParam::SynMod, static_cast<float> (mod));
        }

        randomizeSculpt (snap, v, rng);
    }

    /** SCULPT: off (every knob at its default, bit-exact bypass) or a few blocks within the family ranges. */
    static void randomizeSculpt (KitSnapshot& snap, int v, Rng& rng) noexcept
    {
        const auto setV = [&] (VoiceParam p, float val)
        {
            const int idx = voiceParamIndex (v, p);
            const auto& d = paramDescAt (idx);
            snap.values[static_cast<std::size_t> (idx)] = std::clamp (val, d.minVal, d.maxVal);
        };
        for (auto p : kVoiceSculptParams)
            setV (p, kVoiceParamDescs[static_cast<std::size_t> (p)].defaultVal);

        const auto b = sculptBoundsForVoice (v);
        if (! (rng.nextUnit() < b.pOn))
            return;

        int colorModes = 0;
        for (const auto& r : b.color)
            colorModes += r.hi > 0.0f ? 1 : 0;
        const std::array<float, 4> p {{ colorModes > 0 ? b.pColor : 0.0f, b.cutoff.hi > 0.0f ? b.pFilter : 0.0f,
                                        b.snap.hi > 0.0f ? b.pSnap : 0.0f, b.excite.hi > 0.0f ? b.pExcite : 0.0f }};
        std::array<bool, 4> on {};
        bool any = false;
        for (std::size_t i = 0; i < on.size(); ++i)
        {
            on[i] = rng.nextUnit() < p[i];
            any = any || on[i];
        }
        if (! any) // "on" always means audible: fall back to the family's most likely block
            on[static_cast<std::size_t> (std::max_element (p.begin(), p.end()) - p.begin())] = true;

        const auto amount = [&] (SculptRange r) { return round1 (rng.nextFloat (r.lo, r.hi)); };
        const auto hz = [&] (SculptRange r) { return std::round (r.lo * std::pow (r.hi / r.lo, rng.nextUnit())); };
        if (on[0])
        {
            int pick = rng.nextInt (0, colorModes - 1);
            for (int m = 0; m < 4; ++m)
                if (b.color[static_cast<std::size_t> (m)].hi > 0.0f && pick-- == 0)
                {
                    setV (VoiceParam::SculptColorMode, static_cast<float> (m));
                    setV (VoiceParam::SculptColorAmount, amount (b.color[static_cast<std::size_t> (m)]));
                    break;
                }
        }
        if (on[1])
        {
            setV (VoiceParam::SculptFilterMode, static_cast<float> (b.filterMode));
            setV (VoiceParam::SculptCutoff, hz (b.cutoff));
            setV (VoiceParam::SculptEnv, amount (b.env));
            setV (VoiceParam::SculptReso, amount (b.reso));
        }
        if (on[2])
        {
            setV (VoiceParam::SculptSnap, amount (b.snap));
            setV (VoiceParam::SculptSnapFreq, hz (b.snapFreq));
        }
        if (on[3])
        {
            setV (VoiceParam::SculptExcite, amount (b.excite));
            setV (VoiceParam::SculptFocus, hz (b.focus));
        }
    }

    std::array<bool, kNumVoices> locked {};
    KitSnapshot undoSnapshot = KitSnapshot::makeDefault();
    std::string undoKitName = "Reza Signature";
    bool hasUndo = false;
    std::uint32_t autoSeedState = 0x7a2b4c9du;
};

} // namespace reza
