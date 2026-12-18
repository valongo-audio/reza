#pragma once

// Glue shared by the nine voices that play the SYN circuit: VoiceControl -> SynCircuit inputs.
// Each voice keeps its own SynCircuit, binds it to the profile of its slot (compiled or an --engine-data override)
// and adds its own DC blocker and sanitize after process(). Pure C++17, zero JUCE.

#include "SynCircuit.h"
#include "../../dsp/VoiceBase.h"

namespace reza::dsp
{

/** Trigger input of the hit: the same velocity laws as the other circuits, the SYN knobs latched from the control. */
inline SynCircuit::TriggerInput synTriggerInput (const VoiceControl& ctrl, float velAmp, float velBright,
                                                 const MicroVariation& mv) noexcept
{
    SynCircuit::TriggerInput t {};
    t.velAmp = velAmp;
    t.vel01 = velBright;
    t.bodyAttackMs = velocityAttackMs (velBright) * mv.attackScale;
    t.punch01 = clampf (ctrl.punch01, 0.0f, 1.0f);
    t.pitchDepth = ctrl.gearPitchDepth;
    t.pitchTime = ctrl.gearPitchTime;
    t.wave = static_cast<SynWave> (ctrl.synWave > 2 ? 2 : ctrl.synWave);
    t.mod = static_cast<SynMod> (ctrl.synMod > 3 ? 3 : ctrl.synMod);
    t.filter = static_cast<SynNoiseFilter> (ctrl.synFilter > 2 ? 2 : ctrl.synFilter);
    t.gate = ctrl.synGate;
    t.decayScale = mv.decayScale;
    t.filterScale = mv.filterScale;
    t.pitchRatioVar = mv.pitchRatio;
    return t;
}

/** Live input: Tune (knob + chromatic + bend + Global Tune), Decay, Tone, Reso, Body/Noise and Drive. */
inline SynCircuit::ProcessInput synProcessInput (const VoiceControl& ctrl) noexcept
{
    return { ctrl.tuneSt, clampf (ctrl.decay01, 0.0f, 1.0f), clampf (ctrl.tone01, 0.0f, 1.0f),
             clampf (ctrl.synReso01, 0.0f, 1.0f), ctrl.gearBodyNoise, clampf (ctrl.drive01, 0.0f, 1.0f) };
}

} // namespace reza::dsp
