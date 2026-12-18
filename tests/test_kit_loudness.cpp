#include "check.h"
#include "audit/KitLoudness.h"

#include <cmath>
#include <vector>

using namespace reza;
using namespace reza::audit;

namespace
{

std::vector<float> sine (double hz, double dbfs, double seconds)
{
    const double amp = std::pow (10.0, dbfs / 20.0);
    const auto n = static_cast<std::size_t> (seconds * kAuditSampleRate);
    std::vector<float> v (n);
    for (std::size_t i = 0; i < n; ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * 3.14159265358979323846 * hz * static_cast<double> (i) / kAuditSampleRate));
    return v;
}

} // namespace

TEST (kit_loudness_matches_ebu_reference_sine)
{
    // EBU Tech 3341 case 1: a 1 kHz stereo sine at -23 dBFS reads -23.0 LUFS.
    const auto s = sine (1000.0, -23.0, 20.0);
    CHECK (std::fabs (integratedLufs (s, s) - (-23.0)) < 0.1);

    // Mono content in one channel only is 3 dB quieter.
    const std::vector<float> silent (s.size(), 0.0f);
    CHECK (std::fabs (integratedLufs (s, silent) - (-26.0)) < 0.1);
}

TEST (kit_loudness_gates_silence_and_quiet_tails)
{
    // A loud part followed by an equally long part 60 dB down: the gates keep the loud part only.
    auto loud = sine (1000.0, -20.0, 10.0);
    const auto quiet = sine (1000.0, -80.0, 10.0);
    loud.insert (loud.end(), quiet.begin(), quiet.end());
    CHECK (std::fabs (integratedLufs (loud, loud) - (-20.0)) < 0.2);

    const std::vector<float> silence (static_cast<std::size_t> (kAuditSampleRate), 0.0f);
    CHECK (integratedLufs (silence, silence) <= -120.0);
}

TEST (kit_loudness_pattern_of_a_factory_kit_is_finite_and_audible)
{
    const auto kits = collectKits ("factory");
    CHECK (! kits.empty());
    const auto k = measureKitLoudness (kits.front());
    CHECK (k.valid);
    for (std::size_t i = 0; i < 2; ++i)
    {
        CHECK (std::isfinite (k.lufs[i]) && k.lufs[i] > -40.0 && k.lufs[i] < 0.0);
        CHECK (std::isfinite (k.peakDb[i]) && k.peakDb[i] < 12.0);
    }
    CHECK (k.lufs[1] > k.lufs[0]); // velocity 127 is louder than 100
}
