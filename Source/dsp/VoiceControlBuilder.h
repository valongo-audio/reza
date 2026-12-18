#pragma once

// Smoothed global macro controller and per-voice VoiceControl / SampleLayerControl builders.
// Pure C++17, zero JUCE dependency, zero allocations, zero locks in audio path.

#include "../RezaParams.h"
#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "SampleLayer.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace reza::dsp
{

/** Smooths global performance macros and per-voice controls, building VoiceControl / SampleLayerControl snapshots. */
class VoiceControlBuilder
{
public:
    static constexpr float kVoiceGlideTimeMs = 15.0f;

    void prepare (double sr) noexcept
    {
        const double safeSr = sr > 1000.0 ? sr : 44100.0;
        macroDecaySmooth.prepare (safeSr, 5.0f);
        macroToneSmooth.prepare (safeSr, 5.0f);
        macroPunchSmooth.prepare (safeSr, 5.0f);
        macroTuneSmooth.prepare (safeSr, 5.0f);

        const double glideSamples = std::max (1.0, safeSr * (static_cast<double> (kVoiceGlideTimeMs) * 0.001));
        voiceGlideCoeff = 1.0 - std::exp (-1.0 / glideSamples);
        reset();
    }

    void reset() noexcept
    {
        macroDecaySmooth.snap (0.0f);
        macroToneSmooth.snap (0.0f);
        macroPunchSmooth.snap (0.0f);
        macroTuneSmooth.snap (0.0f);
        curMacroDecay = 0.0f;
        curMacroTone = 0.0f;
        curMacroPunch = 0.0f;
        curMacroTuneSt = 0.0f;
        macrosInitialized = false;

        for (auto& vg : voiceGlide)
            vg.reset();
        voiceInitialized.fill (false);
    }

    void updateMacrosForSample (const ParamBank& params, bool snapOnlyIfUninitialized) noexcept
    {
        const float targetDecay = clampf (params.getMaster (MasterParam::MacroDecay) * 0.01f, -1.0f, 1.0f);
        const float targetTone  = clampf (params.getMaster (MasterParam::MacroTone)  * 0.01f, -1.0f, 1.0f);
        const float targetPunch = clampf (params.getMaster (MasterParam::MacroPunch) * 0.01f, -1.0f, 1.0f);
        const float targetTune  = clampf (params.getMaster (MasterParam::MacroTune), -12.0f, 12.0f);

        if (! macrosInitialized)
        {
            macroDecaySmooth.snap (targetDecay);
            macroToneSmooth.snap (targetTone);
            macroPunchSmooth.snap (targetPunch);
            macroTuneSmooth.snap (targetTune);
            curMacroDecay  = targetDecay;
            curMacroTone   = targetTone;
            curMacroPunch  = targetPunch;
            curMacroTuneSt = targetTune;
            macrosInitialized = true;
        }
        else if (! snapOnlyIfUninitialized)
        {
            macroDecaySmooth.setTarget (targetDecay);
            macroToneSmooth.setTarget (targetTone);
            macroPunchSmooth.setTarget (targetPunch);
            macroTuneSmooth.setTarget (targetTune);
            curMacroDecay  = macroDecaySmooth.next();
            curMacroTone   = macroToneSmooth.next();
            curMacroPunch  = macroPunchSmooth.next();
            curMacroTuneSt = macroTuneSmooth.next();
        }

        if (snapOnlyIfUninitialized)
            return;

        // Per-voice glide for Tone, Punch, Drive, and Gear.
        // Static controls bypass arithmetic for bit-exact identity.
        for (int v = 0; v < kNumVoices; ++v)
        {
            const auto vu = static_cast<std::size_t> (v);
            const RawVoiceTargets raw = readRawTargets (v, params);
            if (! voiceInitialized[vu])
            {
                voiceGlide[vu].snapAll (raw);
                voiceInitialized[vu] = true;
            }
            else
            {
                voiceGlide[vu].stepAll (raw, voiceGlideCoeff);
            }
        }
    }

    VoiceControl makeVoiceControl (int v, const ParamBank& params) const noexcept
    {
        VoiceControl ctrl;
        ctrl.model   = params.getVoiceModel (v);
        const GlobalTuneScope scope = params.getGlobalTuneScope();
        const float tuneMacro = (scope == GlobalTuneScope::All || isTonalVoice (v)) ? curMacroTuneSt : 0.0f;
        ctrl.tuneSt  = clampf (params.getVoice (v, VoiceParam::Tune) + tuneMacro, -24.0f, 24.0f);
        ctrl.decay01 = clampf (params.getVoice (v, VoiceParam::Decay) * 0.01f + curMacroDecay * 0.50f, 0.0f, 1.0f);

        const bool useGlided = (v >= 0 && v < kNumVoices
                                && voiceInitialized[static_cast<std::size_t> (v)]);
        if (useGlided)
        {
            const auto& g = voiceGlide[static_cast<std::size_t> (v)];
            ctrl.tone01             = clampf (g.tone01.value()  + curMacroTone  * 0.50f, 0.0f, 1.0f);
            ctrl.punch01            = clampf (g.punch01.value() + curMacroPunch * 0.50f, 0.0f, 1.0f);
            ctrl.drive01            = g.drive01.value();
            ctrl.gearPitchDepth     = g.gearPitchDepth.value();
            ctrl.gearPitchTime      = g.gearPitchTime.value();
            ctrl.gearBodyNoise      = g.gearBodyNoise.value();
            ctrl.gearVelCurve       = g.gearVelCurve.value();
        }
        else
        {
            const RawVoiceTargets raw = readRawTargets (v, params);
            ctrl.tone01             = clampf (raw.tone01  + curMacroTone  * 0.50f, 0.0f, 1.0f);
            ctrl.punch01            = clampf (raw.punch01 + curMacroPunch * 0.50f, 0.0f, 1.0f);
            ctrl.drive01            = raw.drive01;
            ctrl.gearPitchDepth     = raw.gearPitchDepth;
            ctrl.gearPitchTime      = raw.gearPitchTime;
            ctrl.gearBodyNoise      = raw.gearBodyNoise;
            ctrl.gearVelCurve       = raw.gearVelCurve;
        }

        // Effective humanize combines Master Humanize and per-voice Humanize:
        // Either knob at 0% cleanly locks that voice (or whole kit) to 0; with per-voice at default 20%,
        // sweeping Master Humanize 0% -> 100% covers ~0% -> 90% so Master Humanize has full audible range.
        // SYN knobs: the discrete ones are latched by the voice at the hit; the resonance is smoothed by the circuit.
        const auto synChoice = [&params, v] (VoiceParam p, int maxIdx) noexcept
        {
            return static_cast<std::uint8_t> (std::clamp (static_cast<int> (std::lround (params.getVoice (v, p))), 0, maxIdx));
        };
        ctrl.synWave   = synChoice (VoiceParam::SynWave, 2);
        ctrl.synMod    = synChoice (VoiceParam::SynMod, 3);
        ctrl.synFilter = synChoice (VoiceParam::SynNoiseFilter, 2);
        ctrl.synGate   = params.getVoice (v, VoiceParam::SynNoiseGate) > 0.5f;
        ctrl.synReso01 = clampf (params.getVoice (v, VoiceParam::SynNoiseReso) * 0.01f, 0.0f, 1.0f);

        const float vHum = params.getVoice (v, VoiceParam::Humanize) * 0.01f;
        const float mHum = params.getMaster (MasterParam::Humanize) * 0.01f;
        if (vHum <= 1.0e-5f || mHum <= 1.0e-5f)
        {
            ctrl.humanize01 = 0.0f;
        }
        else
        {
            const float vGate = clampf (vHum / 0.15f, 0.0f, 1.0f);
            const float mGate = clampf (mHum / 0.15f, 0.0f, 1.0f);
            ctrl.humanize01 = clampf (std::max (mHum * vGate * 0.88f, vHum * mGate * 0.88f)
                                      + 0.12f * (mHum * vHum), 0.0f, 1.0f);
        }
        return ctrl;
    }

    SampleLayerControl makeSampleControl (int v, const ParamBank& params) const noexcept
    {
        SampleLayerControl sc;
        const GlobalTuneScope scope = params.getGlobalTuneScope();
        const float tuneMacro = (scope == GlobalTuneScope::All || isTonalVoice (v)) ? curMacroTuneSt : 0.0f;
        sc.mix01       = params.getVoice (v, VoiceParam::SampleMix) * 0.01f;
        sc.pitchSt     = clampf (params.getVoice (v, VoiceParam::SamplePitch) + tuneMacro, -36.0f, 36.0f);
        sc.start01     = params.getVoice (v, VoiceParam::SampleStart) * 0.01f;
        sc.decay01     = clampf (params.getVoice (v, VoiceParam::SampleDecay) * 0.01f + curMacroDecay * 0.50f, 0.0f, 1.0f);
        sc.filterPct   = params.getVoice (v, VoiceParam::SampleFilter);
        sc.reverse     = params.getVoice (v, VoiceParam::SampleReverse) > 0.5f;
        sc.phaseInvert = params.getVoice (v, VoiceParam::SamplePhaseInvert) > 0.5f;
        return sc;
    }

private:
    struct RawVoiceTargets
    {
        float tone01 = 0.5f;
        float punch01 = 0.5f;
        float drive01 = 0.0f;
        float gearPitchDepth = 1.0f;
        float gearPitchTime = 1.0f;
        float gearBodyNoise = 0.0f;
        float gearVelCurve = 0.0f;
    };

    static RawVoiceTargets readRawTargets (int v, const ParamBank& params) noexcept
    {
        RawVoiceTargets t;
        t.tone01             = params.getVoice (v, VoiceParam::Tone)  * 0.01f;
        t.punch01            = params.getVoice (v, VoiceParam::Punch) * 0.01f;
        t.drive01            = params.getVoice (v, VoiceParam::Drive) * 0.01f;
        t.gearPitchDepth     = clampf (params.getVoice (v, VoiceParam::GearPitchDepth) * 0.01f, 0.0f, 2.0f);
        t.gearPitchTime      = clampf (params.getVoice (v, VoiceParam::GearPitchTime) * 0.01f, 0.25f, 2.5f);
        t.gearBodyNoise      = clampf (params.getVoice (v, VoiceParam::GearBodyNoise) * 0.01f, -1.0f, 1.0f);
        t.gearVelCurve       = clampf (params.getVoice (v, VoiceParam::GearVelCurve) * 0.01f, -1.0f, 1.0f);
        return t;
    }

    /** Double-precision one-pole glide with exact target bypass when settled (zero drift on static controls). */
    struct GlideParam
    {
        float target = 0.0f;
        double current = 0.0;
        bool settled = true;

        void snap (float v) noexcept
        {
            target = v;
            current = static_cast<double> (v);
            settled = true;
        }

        void step (float newTarget, double coeff, double snapEps = 1.0e-6) noexcept
        {
            if (settled && isUnchanged (newTarget, target))
                return;

            target = newTarget;
            const double tgt = static_cast<double> (newTarget);
            current += coeff * (tgt - current);
            if (std::fabs (tgt - current) <= snapEps)
            {
                current = tgt;
                settled = true;
                return;
            }
            settled = false;
        }

        float value() const noexcept { return settled ? target : static_cast<float> (current); }
    };

    struct VoiceGlideState
    {
        GlideParam tone01;
        GlideParam punch01;
        GlideParam drive01;
        GlideParam gearPitchDepth;
        GlideParam gearPitchTime;
        GlideParam gearBodyNoise;
        GlideParam gearVelCurve;

        void reset() noexcept
        {
            tone01.snap (0.5f);
            punch01.snap (0.5f);
            drive01.snap (0.0f);
            gearPitchDepth.snap (1.0f);
            gearPitchTime.snap (1.0f);
            gearBodyNoise.snap (0.0f);
            gearVelCurve.snap (0.0f);
        }

        void snapAll (const RawVoiceTargets& raw) noexcept
        {
            tone01.snap (raw.tone01);
            punch01.snap (raw.punch01);
            drive01.snap (raw.drive01);
            gearPitchDepth.snap (raw.gearPitchDepth);
            gearPitchTime.snap (raw.gearPitchTime);
            gearBodyNoise.snap (raw.gearBodyNoise);
            gearVelCurve.snap (raw.gearVelCurve);
        }

        void stepAll (const RawVoiceTargets& raw, double coeff) noexcept
        {
            tone01.step (raw.tone01, coeff);
            punch01.step (raw.punch01, coeff);
            drive01.step (raw.drive01, coeff);
            gearPitchDepth.step (raw.gearPitchDepth, coeff);
            gearPitchTime.step (raw.gearPitchTime, coeff);
            gearBodyNoise.step (raw.gearBodyNoise, coeff);
            gearVelCurve.step (raw.gearVelCurve, coeff);
        }
    };

    SmoothParam macroDecaySmooth;
    SmoothParam macroToneSmooth;
    SmoothParam macroPunchSmooth;
    SmoothParam macroTuneSmooth;
    float curMacroDecay = 0.0f;
    float curMacroTone = 0.0f;
    float curMacroPunch = 0.0f;
    float curMacroTuneSt = 0.0f;
    bool macrosInitialized = false;

    double voiceGlideCoeff = 0.0015;
    std::array<VoiceGlideState, kNumVoices> voiceGlide {};
    std::array<bool, kNumVoices> voiceInitialized {};
};

} // namespace reza::dsp
