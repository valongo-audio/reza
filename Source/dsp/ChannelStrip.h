#pragma once

// Per-voice channel strip: bipolar DJ filter, DC blocker, ChannelEq, ChannelComp,
// smoothed volume/mute/pan, and post-fader Room send.
// Pure C++17, zero JUCE dependency, zero allocations.

#include "ChannelComp.h"
#include "ChannelEq.h"
#include "DspPrimitives.h"

#include <cmath>

namespace reza::dsp
{

/** Targets for the nine per-voice EQ and compressor controls (the defaults are the neutral, bit-exact bypass). */
struct ChannelStripDynamics
{
    ChannelEqSettings eq;
    ChannelCompSettings comp;
};

struct ChannelStrip
{
    SvfFilter djFilter;
    DcBlocker dcBlocker;
    ChannelEq eq;
    ChannelComp comp;
    SmoothParam filterSmooth;
    SmoothParam volSmooth;
    SmoothParam panSmooth;
    SmoothParam muteSmooth;
    SmoothParam roomSendSmooth;
    float lastFilterNorm = 2.0f; // sentinel to force initial coefficient setup
    bool initialized = false;

    void prepare (double sr) noexcept
    {
        djFilter.prepare (sr);
        dcBlocker.prepare (sr);
        eq.prepare (sr);
        comp.prepare (sr);
        filterSmooth.prepare (sr, 5.0f);
        volSmooth.prepare (sr, 5.0f);
        panSmooth.prepare (sr, 5.0f);
        muteSmooth.prepare (sr, 3.0f); // 3 ms click-free mute/solo fade
        roomSendSmooth.prepare (sr, 5.0f);
        reset();
    }

    void reset() noexcept
    {
        djFilter.reset();
        dcBlocker.reset();
        eq.reset();
        comp.reset();
        filterSmooth.snap (0.0f);
        volSmooth.snap (1.0f);
        panSmooth.snap (0.0f);
        muteSmooth.snap (1.0f);
        roomSendSmooth.snap (0.0f);
        lastFilterNorm = 2.0f;
        initialized = false;
    }

    /**
     * Wakes the strip after `numSamples` of silence a sleeping slot did not process: the DJ filter, DC
     * blocker and EQ restart from zero (linear, already under -120 dBFS), the comp detector catches up on the silence,
     * and every smoother snaps to its target on the next process.
     */
    void wakeFromSilence (int numSamples) noexcept
    {
        djFilter.reset();
        dcBlocker.reset();
        eq.reset();
        comp.skipSilence (numSamples);
        lastFilterNorm = 2.0f;
        initialized = false;
    }

    /** Current compressor gain reduction in dB (>= 0), for the per-voice GR meter. */
    float gainReductionDb() const noexcept { return comp.gainReductionDb(); }

    /** Processes a mono voice sample into stereo (outL, outR), computes stereo Room send, and returns post-fader mono level. */
    float process (float in,
                   float trimGain,
                   const ChannelStripDynamics& dyn,
                   float filterPct,
                   float volDb,
                   float panPct,
                   float roomSendPct,
                   bool audible,
                   float& outL,
                   float& outR,
                   float& sendL,
                   float& sendR) noexcept
    {
        const float targetFilter = clampf (filterPct * 0.01f, -1.0f, 1.0f);
        const float targetVol    = dbToGain (clampf (volDb, -60.0f, 6.0f));
        const float targetPan    = clampf (panPct * 0.01f, -1.0f, 1.0f);
        const float targetMute   = audible ? 1.0f : 0.0f;
        const float targetSend   = clampf (roomSendPct * 0.01f, 0.0f, 1.0f);

        if (! initialized)
        {
            filterSmooth.snap (targetFilter);
            volSmooth.snap (targetVol);
            panSmooth.snap (targetPan);
            muteSmooth.snap (targetMute);
            roomSendSmooth.snap (targetSend);
            initialized = true;
        }
        else
        {
            filterSmooth.setTarget (targetFilter);
            volSmooth.setTarget (targetVol);
            panSmooth.setTarget (targetPan);
            muteSmooth.setTarget (targetMute);
            roomSendSmooth.setTarget (targetSend);
        }

        float x = sanitize (in * trimGain);

        // Bipolar DJ Filter: < 0 = LPF (18 kHz -> 120 Hz), 0 = exact bypass, > 0 = HPF (20 Hz -> 4.5 kHz)
        const float f = filterSmooth.next();
        const float af = std::fabs (f);
        if (af > 1.0e-5f)
        {
            if (std::fabs (f - lastFilterNorm) > 1.0e-5f)
            {
                const float fc = (f < 0.0f)
                    ? expRange (1.0f + f, 120.0f, 18000.0f)
                    : expRange (f, 20.0f, 4500.0f);
                djFilter.setParams (fc, 0.78f);
                lastFilterNorm = f;
            }

            const auto svfOut = djFilter.process (x);
            const float filtered = (f < 0.0f) ? svfOut.lp : svfOut.hp;
            const float wet = (af < 0.03f) ? (af / 0.03f) : 1.0f;
            x = x * (1.0f - wet) + filtered * wet;
        }

        // DC blocker, then Channel EQ and Channel Comp (both return x untouched while neutral), then Volume + Mute/Solo fade
        x = sanitize (dcBlocker.process (x));
        x = eq.process (x, dyn.eq);
        x = comp.process (x, dyn.comp);
        const float gain = volSmooth.next() * muteSmooth.next();
        x = sanitize (x * gain);

        // Equal-power pan (-1..+1 -> 0..pi/2)
        const float pan = panSmooth.next();
        const float angle = (pan + 1.0f) * (kPi * 0.25f);
        outL = x * std::cos (angle);
        outR = x * std::sin (angle);

        // Post-fader stereo Room Send (perceptual taper, exact 0.0f when send == 0%)
        const float sendAmt = roomSendSmooth.next();
        if (sendAmt > 1.0e-5f)
        {
            const float sendGain = std::pow (sendAmt, 0.85f);
            sendL = outL * sendGain;
            sendR = outR * sendGain;
        }
        else
        {
            sendL = 0.0f;
            sendR = 0.0f;
        }
        return x;
    }
};

} // namespace reza::dsp
