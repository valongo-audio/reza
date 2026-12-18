#pragma once

// Isolated CLUB Hi-Hat engine (Closed & Open) powered by hybrid 6-bit RomPlayer.
// Pure C++17 DSP depending only on DspPrimitives.h, VoiceBase.h, EngineCurve.h, RomPlayer.h,
// and generated engine/ROM tables; zero JUCE, zero allocations, zero locks, zero I/O in audio.
// Matches the real CLUB IC54 EPROM split: CH reads `kRom909Chat` and OH reads `kRom909Hat`
// with distinct post-DAC analog VCA/filter paths.

#include "../../dsp/DspPrimitives.h"
#include "../../dsp/VoiceBase.h"
#include "../EngineCurve.h"
#include "../RomPlayer.h"
#include "RezaEngine909Data.h"
#include "RezaEngineRoms.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

class Hat909
{
public:
    struct TriggerInput
    {
        float decay01;
        float tone01;
        float punch01;
        float velGain;
        float velBright;
        float velDecScale;
        float microAttackScale;
        float microDecayScale;
        float microFilterScale;
        float microPitchRatio;
    };

    struct ProcessInput
    {
        float decay01;
        float tone01;
        float punch01;
        float drive01;
        float tuneSt;
    };

    explicit Hat909 (bool open = false) noexcept
        : openHat (open)
    {
    }

    void setOpen (bool open) noexcept
    {
        if (openHat == open)
            return;
        openHat = open;
        if (! customRom)
            rom.setTable (openHat ? &kRom909Hat : &kRom909Chat);
    }

    void setData (const Hat909Data* engineData) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultHat909Data;
        const float curTone = toneSmooth.value();
        const float curPunch = punchSmooth.value();
        toneSmooth.prepare (sampleRate, data->glideMs);
        punchSmooth.prepare (sampleRate, data->glideMs);
        toneSmooth.snap (curTone);
        punchSmooth.snap (curPunch);
    }

    const Hat909Data* getData() const noexcept
    {
        return data;
    }

    void setRomTable (const RomTable* romTable) noexcept
    {
        customRom = (romTable != nullptr);
        rom.setTable (customRom ? romTable : (openHat ? &kRom909Hat : &kRom909Chat));
    }

    static constexpr float baseFreqHz() noexcept
    {
        return kDefaultHat909Data.baseFreqHz;
    }

    static float computeDecayMs (bool isOpen, float decay01) noexcept
    {
        return isOpen ? kDefaultHat909Data.ohDecayMs.eval (decay01)
                      : kDefaultHat909Data.chDecayMs.eval (decay01);
    }

    void prepare (double sr,
                  const Hat909Data* engineData = &kDefaultHat909Data,
                  const RomTable* romTable = nullptr) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultHat909Data;
        customRom = (romTable != nullptr);
        sampleRate = sr > 1000.0 ? sr : 44100.0;

        rom.prepare (sampleRate);
        rom.setTable (customRom ? romTable : (openHat ? &kRom909Hat : &kRom909Chat));
        chVcaEnv.prepare (sampleRate);
        chAtkEnv.prepare (sampleRate);
        ohVcaEnv.prepare (sampleRate);
        toneSmooth.prepare (sampleRate, data->glideMs);
        punchSmooth.prepare (sampleRate, data->glideMs);
        reset();
    }

    void reset() noexcept
    {
        rom.reset();
        chVcaEnv.reset();
        chAtkEnv.reset();
        ohVcaEnv.reset();
        toneSmooth.snap (0.5f);
        punchSmooth.snap (0.5f);

        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        microDecayScale = 1.0f;
        microFilterScale = 1.0f;
        microPitchRatio = 1.0f;
    }

    bool isActive() const noexcept
    {
        if (! rom.isPlaying())
            return false;
        return openHat ? ohVcaEnv.isActive()
                       : (chVcaEnv.isActive() || chAtkEnv.isActive());
    }

    void trigger (const TriggerInput& in) noexcept
    {
        const Hat909Data& d = *data;

        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        microDecayScale = in.microDecayScale;
        microFilterScale = in.microFilterScale;
        microPitchRatio = in.microPitchRatio;

        const float decay = clampf (in.decay01, 0.0f, 1.0f);
        const float tone  = clampf (in.tone01,  0.0f, 1.0f);
        const float punch = clampf (in.punch01, 0.0f, 1.0f);
        toneSmooth.snap (tone);
        punchSmooth.snap (punch);

        const float decScale = velDecScale * microDecayScale;
        rom.trigger (0.0f, true);

        if (openHat)
        {
            chVcaEnv.reset();
            chAtkEnv.reset();
            const float attMs = velocityAttackMs (velBright, d.ohAttackMs, d.ohGhostAttackMs) * in.microAttackScale;
            const float decMs = std::max (4.0f, d.ohDecayMs.eval (decay) * decScale);
            ohVcaEnv.trigger (attMs, decMs);
        }
        else
        {
            ohVcaEnv.reset();
            const float baseAttMs = velocityAttackMs (velBright, d.chAttackMs, d.chGhostAttackMs);
            const float softAttMs = (punch < 0.5f) ? ((0.5f - punch) * 2.0f * std::max (0.0f, d.chSoftPunchAttackMs)) : 0.0f;
            const float attMs     = (baseAttMs + softAttMs) * in.microAttackScale;
            const float decMs     = std::max (4.0f, d.chDecayMs.eval (decay) * decScale);
            chVcaEnv.trigger (attMs, decMs);

            const float boostMs = std::max (2.0f, d.chPunchBoostMs * (0.65f + 0.35f * velBright));
            chAtkEnv.trigger (attMs, boostMs);
        }
    }

    float process (const ProcessInput& in, NoiseGen& /*noise*/) noexcept
    {
        if (! isActive())
            return 0.0f;

        const Hat909Data& d = *data;
        const float decay = clampf (in.decay01, 0.0f, 1.0f);
        toneSmooth.setTarget (clampf (in.tone01, 0.0f, 1.0f));
        punchSmooth.setTarget (clampf (in.punch01, 0.0f, 1.0f));
        const float sTone  = toneSmooth.next();
        const float sPunch = punchSmooth.next();

        // Variable-clock ZOH playback (no anti-alias) + 6-bit DAC quantization (Gear neutral = 6 bits).
        const float pitchRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f)) * microPitchRatio;
        constexpr float dacBits = 6.0f; // the native DAC depth of the ROM (COLOR Bits replaces ROM Bits)
        const float dacOut     = rom.nextRaw (pitchRatio, dacBits);

        // Post-DAC analog VCA (dedicated CH/OH ROM sub-tables, avoiding double decay at default/max).
        const float decScale = velDecScale * microDecayScale;
        float vcaGain = 0.0f;
        if (openHat)
        {
            const float decMs = std::max (4.0f, d.ohDecayMs.eval (decay) * decScale);
            ohVcaEnv.setDecayMs (decMs);
            vcaGain = ohVcaEnv.next();
        }
        else
        {
            const float decMs = std::max (4.0f, d.chDecayMs.eval (decay) * decScale);
            chVcaEnv.setDecayMs (decMs);
            const float env = chVcaEnv.next();
            const float atk = chAtkEnv.next();
            const float boost = std::max (0.0f, d.chPunchBoost.eval (sPunch)) * (0.45f + 0.55f * velBright);
            vcaGain = env * (1.0f + boost * atk);
        }

        // Post-DAC analog filter (HP/LP/Tilt controlled by Tone and micro-variation).
        // Velocity darkens ghost notes smoothly while keeping vel=127 neutral (0 offset).
        const float ghostDarken = (1.0f - velBright) * 0.55f;
        const float effTone = clampf (sTone - ghostDarken, 0.0f, 1.0f);

        RomPlayer::PostFilterParams filt;
        filt.hpHz = (openHat ? d.ohHpHz : d.chHpHz) * microFilterScale;
        filt.hpQ  = 0.707f;
        filt.lpHz = d.toneLpHz.eval (effTone) * microFilterScale;
        filt.lpQ  = 0.707f;
        filt.tilt = clampf ((openHat ? d.ohToneTilt.eval (effTone) : d.chToneTilt.eval (effTone)), -1.0f, 1.0f);

        const float shaped = rom.processPost (dacOut, vcaGain, filt);

        const float outGain = openHat ? d.ohOutGain : d.chOutGain;
        float sig = shaped * outGain * velGain;
        if (in.drive01 > 1.0e-4f || d.satBaseWarmth > 1.0e-4f)
            sig = voiceSatAsym (sig, in.drive01, velBright, d.satBaseWarmth);

        return sanitize (sig);
    }

private:
    bool openHat = false;
    bool customRom = false;
    double sampleRate = 48000.0;
    const Hat909Data* data = &kDefaultHat909Data;

    RomPlayer rom;
    ExpEnv chVcaEnv;
    ExpEnv chAtkEnv;
    ExpEnv ohVcaEnv;
    SmoothParam toneSmooth;
    SmoothParam punchSmooth;

    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float microDecayScale = 1.0f;
    float microFilterScale = 1.0f;
    float microPitchRatio = 1.0f;
};

} // namespace reza::dsp
