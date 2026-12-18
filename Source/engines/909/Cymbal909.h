#pragma once

// Isolated CLUB Cymbal engine (Crash & Ride) powered by hybrid 6-bit RomPlayer.
// Pure C++17 DSP depending only on DspPrimitives.h, VoiceBase.h, EngineCurve.h, RomPlayer.h,
// and generated engine/ROM tables; zero JUCE, zero allocations, zero locks, zero I/O in audio.
// Crash uses `kRom909Crash` and Ride uses `kRom909Ride` through a variable-clock ZOH reader,
// 6-bit DAC quantizer (Gear neutral = 6 bits), and post-DAC analog VCA/filter stage.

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

class Cymbal909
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

    explicit Cymbal909 (bool ride = false) noexcept
        : rideMode (ride),
          data (ride ? &kDefaultRide909Data : &kDefaultCrash909Data)
    {
    }

    void setRideMode (bool ride) noexcept
    {
        if (rideMode == ride)
            return;

        rideMode = ride;
        if (! customData)
            data = rideMode ? &kDefaultRide909Data : &kDefaultCrash909Data;
        if (! customRom)
            rom.setTable (rideMode ? &kRom909Ride : &kRom909Crash);
    }

    void setData (const Cymbal909Data* engineData) noexcept
    {
        customData = (engineData != nullptr);
        data = customData ? engineData : (rideMode ? &kDefaultRide909Data : &kDefaultCrash909Data);
        const float curTone = toneSmooth.value();
        const float curPunch = punchSmooth.value();
        toneSmooth.prepare (sampleRate, data->glideMs);
        punchSmooth.prepare (sampleRate, data->glideMs);
        toneSmooth.snap (curTone);
        punchSmooth.snap (curPunch);
    }

    const Cymbal909Data* getData() const noexcept
    {
        return data;
    }

    void setRomTable (const RomTable* romTable) noexcept
    {
        customRom = (romTable != nullptr);
        rom.setTable (customRom ? romTable : (rideMode ? &kRom909Ride : &kRom909Crash));
    }

    static constexpr float baseFreqHz (bool isRide = false) noexcept
    {
        return isRide ? kDefaultRide909Data.baseFreqHz : kDefaultCrash909Data.baseFreqHz;
    }

    static float computeDecayMs (bool isRide, float decay01) noexcept
    {
        return isRide ? kDefaultRide909Data.decayMs.eval (decay01)
                      : kDefaultCrash909Data.decayMs.eval (decay01);
    }

    void prepare (double sr,
                  const Cymbal909Data* engineData = nullptr,
                  const RomTable* romTable = nullptr) noexcept
    {
        customData = (engineData != nullptr);
        data = customData ? engineData : (rideMode ? &kDefaultRide909Data : &kDefaultCrash909Data);
        customRom = (romTable != nullptr);
        sampleRate = sr > 1000.0 ? sr : 44100.0;

        rom.prepare (sampleRate);
        rom.setTable (customRom ? romTable : (rideMode ? &kRom909Ride : &kRom909Crash));
        vcaEnv.prepare (sampleRate);
        atkEnv.prepare (sampleRate);
        toneSmooth.prepare (sampleRate, data->glideMs);
        punchSmooth.prepare (sampleRate, data->glideMs);
        reset();
    }

    void reset() noexcept
    {
        rom.reset();
        vcaEnv.reset();
        atkEnv.reset();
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
        return rom.isPlaying() && (vcaEnv.isActive() || atkEnv.isActive());
    }

    void trigger (const TriggerInput& in) noexcept
    {
        const Cymbal909Data& d = *data;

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

        rom.trigger (0.0f, true);

        const float baseAttMs = velocityAttackMs (velBright, d.attackMs, d.ghostAttackMs);
        const float softAttMs = (punch < 0.5f) ? ((0.5f - punch) * 2.0f * std::max (0.0f, d.softPunchAttackMs)) : 0.0f;
        const float attMs     = (baseAttMs + softAttMs) * in.microAttackScale;
        const float rawDecMs  = (decay >= 0.495f) ? 1.0e8f : d.decayMs.eval (decay);
        const float decMs     = std::max (8.0f, rawDecMs * velDecScale * microDecayScale);
        vcaEnv.trigger (attMs, decMs);

        const float boostMs = std::max (2.0f, d.punchBoostMs * (0.65f + 0.35f * velBright));
        atkEnv.trigger (attMs, boostMs);
    }

    float process (const ProcessInput& in, NoiseGen& /*noise*/) noexcept
    {
        if (! isActive())
            return 0.0f;

        const Cymbal909Data& d = *data;
        const float decay = clampf (in.decay01, 0.0f, 1.0f);
        toneSmooth.setTarget (clampf (in.tone01, 0.0f, 1.0f));
        punchSmooth.setTarget (clampf (in.punch01, 0.0f, 1.0f));
        const float sTone  = toneSmooth.next();
        const float sPunch = punchSmooth.next();

        // Variable-clock ZOH playback (positive tuneSt speeds up clock -> raises bright/hi_edge)
        // + 6-bit DAC quantization (Gear neutral 0.65 = 6 bits).
        const float clampedTune = clampf (in.tuneSt, -12.0f, 12.0f);
        const float tune01 = (clampedTune + 12.0f) * (1.0f / 24.0f);
        const float excessSt = clampf (in.tuneSt - clampedTune, -12.0f, 12.0f);
        const float excessRatio = (excessSt != 0.0f) ? semitonesToRatio (excessSt) : 1.0f;
        const float pitchRatio = d.tunePitchRatio.eval (tune01) * excessRatio * microPitchRatio;

        constexpr float dacBits = 6.0f; // the native DAC depth of the ROM (COLOR Bits replaces ROM Bits)
        const float dacOut  = rom.nextRaw (pitchRatio, dacBits);

        // Post-DAC analog VCA: flat unity at decay01 >= 0.50 (zero double decay on ROM), tightening below 0.50.
        const float rawDecMs = (decay >= 0.495f) ? 1.0e8f : d.decayMs.eval (decay);
        const float decMs    = std::max (8.0f, rawDecMs * velDecScale * microDecayScale);
        vcaEnv.setDecayMs (decMs);
        const float env = vcaEnv.next();
        const float atk = atkEnv.next();
        const float boost = std::max (0.0f, d.punchBoost.eval (sPunch)) * (0.45f + 0.55f * velBright);
        const float vcaGain = env * (1.0f + boost * atk);

        // Post-DAC analog filter (HP/LP/Tilt controlled by Tone and velocity darkening on ghost hits).
        const float ghostDarken = (1.0f - velBright) * 0.55f;
        const float effTone = clampf (sTone - ghostDarken, 0.0f, 1.0f);

        RomPlayer::PostFilterParams filt;
        filt.hpHz = d.hpHz * microFilterScale;
        filt.hpQ  = 0.707f;
        filt.lpHz = d.toneLpHz.eval (effTone) * microFilterScale;
        filt.lpQ  = 0.707f;
        filt.tilt = clampf (d.toneTilt.eval (effTone), -1.0f, 1.0f);

        float sig = rom.processPost (dacOut, vcaGain, filt) * d.outGain * velGain;
        if (in.drive01 > 1.0e-4f || d.satBaseWarmth > 1.0e-4f)
            sig = voiceSatAsym (sig, in.drive01, velBright, d.satBaseWarmth);

        return sanitize (sig);
    }

private:
    bool rideMode = false;
    bool customData = false;
    bool customRom = false;
    double sampleRate = 48000.0;
    const Cymbal909Data* data = &kDefaultCrash909Data;

    RomPlayer rom;
    ExpEnv vcaEnv;
    ExpEnv atkEnv;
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
