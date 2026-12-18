#pragma once

// PCM hit: the shared playback of the 10 707 classes. The PCM engine plays samples: each voice is one 8-bit
// ROM read at a fixed clock, so a hit is RomPlayer -> VCA (hold + exponential Decay) -> Tone (LP below 50,
// tilt above) -> Drive. Punch lifts or ducks the first milliseconds; on the snares (snappyHz > 0) it also sets the
// gain of the band above a complementary crossover, x + (g - 1) * (x - LP(x)), so SD SNAPPY moves the wires (g = 1 at
// Punch 50: the ROM as it was). At Decay, Tone and Punch 50 the ROM plays as the ROM's default take.
// The last 20 ms of the ROM (longer when tuned down) fade out by 80 dB, linear in dB, so no hit ends on
// a step (RomPlayer's own 32-sample taper, shared with the 909, is too short), and the hit stays active 40 ms
// of silence after it, so the voice's 18 Hz DC blocker rings out instead of being cut. A retrigger hands the ringing
// hit to a second player that fades out in 2 ms, so a new hit never clicks. Constants in library/engines/pcm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../../dsp/VoiceBase.h"
#include "../EngineCurve.h"
#include "../RomPlayer.h"
#include "RezaEngine707Data.h"
#include "RezaEngineRoms.h"

#include <array>
#include <cmath>
#include <cstddef>

namespace reza::dsp
{

struct Rom707Trigger
{
    float tone01;
    float velGain;
    float velBright;
    float decayScale;  // Humanize breathing
    float filterScale; // Humanize colour
    float pitchRatio;  // Humanize cents
};

struct Rom707Process
{
    float decay01;
    float tone01;
    float punch01;
    float drive01;
    float tuneSt;
};

inline Rom707Trigger rom707Trigger (const VoiceControl& c, float velGain, float velBright, const MicroVariation& mv) noexcept
{
    return { clampf (c.tone01, 0.0f, 1.0f), velGain, velBright, mv.decayScale, mv.filterScale, mv.pitchRatio };
}

inline Rom707Process rom707Process (const VoiceControl& c) noexcept
{
    return { clampf (c.decay01, 0.0f, 1.0f), clampf (c.tone01, 0.0f, 1.0f), clampf (c.punch01, 0.0f, 1.0f),
             clampf (c.drive01, 0.0f, 1.0f), c.tuneSt };
}

/** One 707 ROM and its data (Rom707Data or Conga707Data: same playback fields). */
template <typename Data>
class Rom707Hit
{
public:
    void setSource (const RomTable* rom, const Data* newData) noexcept
    {
        table = rom;
        data = newData;
        for (auto& p : players)
            p.rom.setTable (table);
    }

    const Data* getData() const noexcept { return data; }

    void prepare (double sr) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        for (auto& p : players)
        {
            p.rom.prepare (sampleRate);
            p.rom.setTable (table);
        }
        toneSmooth.prepare (sampleRate, data->toneSmoothMs);
        snappySmooth.prepare (sampleRate, data->toneSmoothMs);
        snappyLp.prepare (sampleRate);
        snappyHz = -1.0f;
        endFadeSamples = std::max (1.0f, static_cast<float> (sampleRate) * kEndFadeMs * 0.001f);
        tailSamples = static_cast<int> (sampleRate * kTailMs * 0.001);
        reset();
    }

    void reset() noexcept
    {
        for (auto& p : players)
        {
            p.rom.reset();
            p.active = false;
            p.vca = 0.0f;
            p.fade = 0.0f;
            p.fadeStep = 0.0f;
            p.romPos = 0.0;
            p.romStep = 1.0;
        }
        current = 0;
        toneSmooth.snap (0.5f);
        snappySmooth.snap (1.0f);
        snappyLp.reset();
        snapSnappy = true;
        tailLeft = 0;
        samplesToUpdate = 0;
        velBright = 0.0f;
    }

    void trigger (const Rom707Trigger& in) noexcept
    {
        const bool wasActive = players[0].active || players[1].active; // the silent tail does not count
        auto& old = players[current];
        if (old.active)
            old.fadeStep = 1.0f / std::max (1.0f, static_cast<float> (sampleRate) * kRetriggerFadeMs * 0.001f);

        current ^= 1;
        auto& p = players[current];
        p.rom.trigger (0.0f, true);
        p.active = p.rom.isPlaying();
        p.vca = 1.0f;
        p.fade = 1.0f;
        p.fadeStep = 0.0f;
        p.gain = in.velGain * data->level;
        p.decayScale = in.decayScale;
        p.filterScale = in.filterScale;
        p.pitchVar = in.pitchRatio;
        p.holdLeft = static_cast<int> (static_cast<float> (sampleRate) * data->holdMs * 0.001f);
        p.punchLen = std::max (1, static_cast<int> (static_cast<float> (sampleRate) * data->punchMs * 0.001f));
        p.punchLeft = p.punchLen;
        p.romPos = 0.0;
        tailLeft = tailSamples;
        velBright = in.velBright;
        if (! wasActive)
        {
            toneSmooth.snap (in.tone01);
            snappyLp.reset();
            snapSnappy = true; // the first control block snaps the band gain to this hit's Punch
        }
        samplesToUpdate = 0;
    }

    float process (const Rom707Process& in) noexcept
    {
        if (! players[0].active && ! players[1].active)
        {
            // Silent tail: the voice's DC blocker decays (about 40 dB) before the voice goes idle.
            if (tailLeft > 0)
                --tailLeft;
            return 0.0f;
        }
        toneSmooth.setTarget (in.tone01);
        const float tone = toneSmooth.next();
        if (--samplesToUpdate <= 0)
        {
            samplesToUpdate = kControlInterval;
            const float tauSec = std::max (0.0005f, data->decayMs.eval (in.decay01) * 0.001f);
            for (auto& p : players)
                p.decayMul = std::exp (-1.0f / (tauSec * std::max (0.05f, p.decayScale) * static_cast<float> (sampleRate)));
            lpHz = data->toneLpHz.eval (tone);
            tilt = clampf (data->toneTilt.eval (tone), -1.0f, 1.0f);
            punchAmt = (in.punch01 - 0.5f) * 2.0f * data->punchDepth;
            pitch = data->pitchRatio * std::exp2 (in.tuneSt / 12.0f);
            bits = table != nullptr ? static_cast<float> (table->bitDepth) : 8.0f; // the ROM's own DAC depth
            // RomPlayer's clock step, mirrored to know how far each player is from the end of the ROM.
            const double clock = table != nullptr ? static_cast<double> (table->sampleRate) / sampleRate : 1.0;
            for (auto& p : players)
            {
                const float rate = clampf (pitch * p.pitchVar, 0.125f, 8.0f);
                p.romStep = clock * static_cast<double> (rate);
                // Tuned down, the fade covers the same stretch of ROM (its 8-bit tail reaches zero just as early).
                p.fadeLen = endFadeSamples / std::min (1.0f, rate);
            }
            if (data->snappyHz > 0.0f)
            {
                if (data->snappyHz != snappyHz)
                {
                    snappyHz = data->snappyHz;
                    snappyLp.setParams (snappyHz, 0.707f);
                }
                snappySmooth.setTarget (snappyGain (in.punch01));
                if (snapSnappy)
                    snappySmooth.snap (snappyGain (in.punch01));
            }
            snapSnappy = false;
        }

        float sum = 0.0f;
        for (auto& p : players)
        {
            if (! p.active)
                continue;
            const float raw = p.rom.nextRaw (pitch * p.pitchVar, bits);
            float punchGain = 1.0f;
            if (p.punchLeft > 0)
            {
                punchGain += punchAmt * static_cast<float> (p.punchLeft) / static_cast<float> (p.punchLen);
                --p.punchLeft;
            }
            const RomPlayer::PostFilterParams filt { data->hpHz, 0.707f, lpHz * p.filterScale, 0.707f, tilt };
            sum += p.rom.processPost (raw, p.vca * p.gain * p.fade * punchGain * endFade (p), filt);
            p.romPos += p.romStep;

            if (p.holdLeft > 0)
                --p.holdLeft;
            else
                p.vca *= p.decayMul;
            if (p.fadeStep > 0.0f)
                p.fade -= p.fadeStep;
            if (! p.rom.isPlaying() || p.vca < 1.0e-5f || p.fade <= 0.0f)
                p.active = false;
        }
        if (data->snappyHz > 0.0f)
        {
            // Complementary split: LP + g * (x - LP), so Punch 0 leaves the plain 12 dB/oct low-pass. At g = 1
            // (Punch 50) this adds exactly zero.
            const float high = sum - snappyLp.processLP (sum);
            sum += (snappySmooth.next() - 1.0f) * high;
        }
        return voiceSatSym (sum, in.drive01, velBright, data->satWarmth);
    }

    bool isActive() const noexcept
    {
        return players[0].active || players[1].active || tailLeft > 0;
    }

private:
    static constexpr float kRetriggerFadeMs = 2.0f;
    static constexpr float kEndFadeMs = 20.0f;
    static constexpr float kEndFadeDb = 80.0f;
    static constexpr double kTailMs = 40.0;
    static constexpr int kControlInterval = 32;

    /** Wire band gain for Punch: 0 dB at 50, snappyCutDb at 0 (squared, so most of the cut sits low), snappyBoostDb
        at 100. */
    float snappyGain (float punch01) const noexcept
    {
        const float p = clampf (punch01, 0.0f, 1.0f);
        const float below = 1.0f - 2.0f * p;
        const float db = p < 0.5f ? data->snappyCutDb * below * below : data->snappyBoostDb * (2.0f * p - 1.0f);
        return std::pow (10.0f, db / 20.0f);
    }

    /** Over the last kEndFadeMs of the ROM (host time; longer when tuned down, see fadeLen) the gain falls kEndFadeDb,
        linear in dB: 16 dB per 4 ms, which stays under the audit's 40 dB cliff even on top of the snares' and the
        rim's own steep drop near the end (a power law or a shorter fade does not). 1 before that. */
    struct Player;
    float endFade (const Player& p) const noexcept
    {
        if (table == nullptr)
            return 1.0f;
        const double left = (static_cast<double> (table->length) - p.romPos) / p.romStep;
        if (left >= static_cast<double> (p.fadeLen))
            return 1.0f;
        const float r = clampf (static_cast<float> (left) / p.fadeLen, 0.0f, 1.0f);
        return std::pow (10.0f, -kEndFadeDb * (1.0f - r) / 20.0f);
    }

    struct Player
    {
        RomPlayer rom;
        bool active = false;
        float vca = 0.0f;
        float decayMul = 1.0f;
        float gain = 0.0f;
        float fade = 0.0f;
        float fadeStep = 0.0f;
        float decayScale = 1.0f;
        float filterScale = 1.0f;
        float pitchVar = 1.0f;
        int holdLeft = 0;
        int punchLen = 1;
        int punchLeft = 0;
        double romPos = 0.0;  // ROM frames read so far (mirrors RomPlayer's phase)
        double romStep = 1.0; // ROM frames per host sample
        float fadeLen = 960.0f; // end fade length in host samples
    };

    const RomTable* table = nullptr;
    const Data* data = nullptr;
    double sampleRate = 44100.0;
    std::array<Player, 2> players {};
    int current = 0;
    SmoothParam toneSmooth;
    SmoothParam snappySmooth;
    SvfFilter snappyLp;
    float snappyHz = -1.0f;
    bool snapSnappy = true;
    float endFadeSamples = 960.0f;
    int tailSamples = 1920;
    int tailLeft = 0;
    int samplesToUpdate = 0;
    float lpHz = 48000.0f;
    float tilt = 0.0f;
    float punchAmt = 0.0f;
    float pitch = 1.0f;
    float bits = 8.0f;
    float velBright = 0.0f;
};

/** A 707 class: the ROMs of its slot variants (Kick A/B, Low/Mid/High Tom...) and the one this voice plays. */
template <typename Data, std::size_t N>
class Rom707Variants
{
public:
    struct Source
    {
        const RomTable* rom;
        const Data* compiled;
    };

    explicit Rom707Variants (const std::array<Source, N>& variantSources) noexcept
        : sources (variantSources)
    {
        apply();
    }

    /** Data of the variant this voice plays; null restores its compiled data. */
    void setData (const Data* newData) noexcept
    {
        custom[selected] = newData;
        apply();
    }

    const Data* getData() const noexcept { return hit.getData(); }

    void prepare (double sr) noexcept { hit.prepare (sr); }
    void reset() noexcept { hit.reset(); }
    void trigger (const Rom707Trigger& in) noexcept { hit.trigger (in); }
    float process (const Rom707Process& in) noexcept { return hit.process (in); }
    bool isActive() const noexcept { return hit.isActive(); }

protected:
    void select (std::size_t variant) noexcept
    {
        selected = variant < N ? variant : 0;
        apply();
    }

private:
    void apply() noexcept
    {
        const auto& src = sources[selected];
        hit.setSource (src.rom, custom[selected] != nullptr ? custom[selected] : src.compiled);
    }

    std::array<Source, N> sources;
    std::array<const Data*, N> custom {};
    std::size_t selected = 0;
    Rom707Hit<Data> hit;
};

} // namespace reza::dsp
