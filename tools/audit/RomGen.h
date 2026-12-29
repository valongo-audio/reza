#pragma once

// Build-time ROM table generator for reza_library_gen: 6-bit 909 tables and 8-bit 707 ones.
// Pure C++17, zero JUCE. Produces build/generated/RezaEngineRoms.h from either:
//   - REZA_ROMS_DIR=<folder> (default library/roms): <folder>/909/{chat,hat,crash,ride}.wav and
//                          <folder>/707/*.wav (CC0 WAVs, see library/roms/SOURCES.md)
//   - REZA_ROMS_DIR=OFF:   DSP synthesis driven by library/engines/909.xml and 707.xml

#include "EngineXml.h"
#include "dsp/DspPrimitives.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace reza::audit
{

struct GeneratedRomTable
{
    std::string symbolSuffix; // "909Hat", "707KickA": the table is kRom<symbolSuffix>
    std::vector<std::int16_t> samples;
    float sampleRate  = 48000.0f;
    std::uint8_t bitDepth = 6u;
    float fullScale   = 31.0f;
    float nominalGain = 1.0f;
    float envTauSec   = 0.0f;
    float envMaxGain  = 1.0f;
};

namespace rom_gen_detail
{

inline std::uint16_t readU16LE (const unsigned char* p)
{
    return static_cast<std::uint16_t> (p[0] | (static_cast<std::uint16_t> (p[1]) << 8));
}

inline std::uint32_t readU32LE (const unsigned char* p)
{
    return static_cast<std::uint32_t> (p[0])
         | (static_cast<std::uint32_t> (p[1]) << 8)
         | (static_cast<std::uint32_t> (p[2]) << 16)
         | (static_cast<std::uint32_t> (p[3]) << 24);
}

inline std::string romFloatLiteral (float v)
{
    char buf[48];
    std::snprintf (buf, sizeof (buf), "%.9g", static_cast<double> (v));
    std::string s (buf);
    if (s.find_first_of (".eE") == std::string::npos)
        s += ".0";
    return s + "f";
}

/** Reads PCM 16/24/32-bit or IEEE float 32-bit WAV as mono float buffer. */
inline bool readWavMono (const std::filesystem::path& path,
                         std::vector<float>& outMono,
                         int& outSampleRate,
                         std::string& error)
{
    std::ifstream f (path, std::ios::binary);
    if (! f)
    {
        error = "cannot open WAV: " + path.string();
        return false;
    }
    const std::vector<unsigned char> bytes ((std::istreambuf_iterator<char> (f)),
                                             std::istreambuf_iterator<char>());
    if (bytes.size() < 44u || std::string (reinterpret_cast<const char*> (bytes.data()), 4) != "RIFF"
        || std::string (reinterpret_cast<const char*> (bytes.data() + 8), 4) != "WAVE")
    {
        error = "invalid RIFF/WAVE header: " + path.string();
        return false;
    }

    bool haveFmt = false;
    std::uint16_t formatTag = 0u;
    std::uint16_t channels = 0u;
    std::uint32_t sampleRate = 0u;
    std::uint16_t bitsPerSample = 0u;
    const unsigned char* dataPtr = nullptr;
    std::uint32_t dataSize = 0u;

    std::size_t pos = 12u;
    while (pos + 8u <= bytes.size())
    {
        const std::string id (reinterpret_cast<const char*> (bytes.data() + pos), 4);
        const std::uint32_t chunkSize = readU32LE (bytes.data() + pos + 4u);
        const std::size_t bodyPos = pos + 8u;
        if (bodyPos + chunkSize > bytes.size())
            break;

        if (id == "fmt " && chunkSize >= 16u)
        {
            const unsigned char* p = bytes.data() + bodyPos;
            formatTag     = readU16LE (p);
            channels      = readU16LE (p + 2u);
            sampleRate    = readU32LE (p + 4u);
            bitsPerSample = readU16LE (p + 14u);
            if (formatTag == 0xFFFEu && chunkSize >= 40u) // WAVE_FORMAT_EXTENSIBLE
                formatTag = readU16LE (p + 24u);
            haveFmt = true;
        }
        else if (id == "data")
        {
            dataPtr = bytes.data() + bodyPos;
            dataSize = chunkSize;
        }

        pos = bodyPos + chunkSize + (chunkSize & 1u);
    }

    if (! haveFmt || dataPtr == nullptr || channels == 0u || sampleRate < 8000u)
    {
        error = "missing fmt/data chunk in WAV: " + path.string();
        return false;
    }

    const std::size_t bytesPerSample = bitsPerSample / 8u;
    if (bytesPerSample == 0u || (formatTag != 1u && formatTag != 3u))
    {
        error = "unsupported WAV format in " + path.string();
        return false;
    }
    const std::size_t frameBytes = bytesPerSample * channels;
    const std::size_t numFrames = dataSize / frameBytes;
    if (numFrames == 0u)
    {
        error = "empty WAV data: " + path.string();
        return false;
    }

    outMono.resize (numFrames);
    const float invCh = 1.0f / static_cast<float> (channels);
    for (std::size_t i = 0; i < numFrames; ++i)
    {
        float sum = 0.0f;
        for (std::uint16_t c = 0; c < channels; ++c)
        {
            const unsigned char* p = dataPtr + i * frameBytes + c * bytesPerSample;
            float v = 0.0f;
            if (formatTag == 3u && bitsPerSample == 32u)
            {
                std::uint32_t u = readU32LE (p);
                std::memcpy (&v, &u, sizeof (float));
            }
            else if (formatTag == 1u && bitsPerSample == 16u)
            {
                const auto s = static_cast<std::int16_t> (readU16LE (p));
                v = static_cast<float> (s) / 32768.0f;
            }
            else if (formatTag == 1u && bitsPerSample == 24u)
            {
                std::int32_t s = static_cast<std::int32_t> (p[0])
                               | (static_cast<std::int32_t> (p[1]) << 8)
                               | (static_cast<std::int32_t> (p[2]) << 16);
                if (s & 0x00800000)
                    s |= ~0x00FFFFFF;
                v = static_cast<float> (s) / 8388608.0f;
            }
            else if (formatTag == 1u && bitsPerSample == 32u)
            {
                const auto s = static_cast<std::int32_t> (readU32LE (p));
                v = static_cast<float> (s) / 2147483648.0f;
            }
            else
            {
                error = "unsupported WAV bit depth in " + path.string();
                return false;
            }
            sum += std::isfinite (v) ? v : 0.0f;
        }
        outMono[i] = sum * invCh;
    }

    outSampleRate = static_cast<int> (sampleRate);
    return true;
}

/** Windowed-sinc resampler (identity copy when srcSr == dstSr). */
inline std::vector<float> resampleMono (const std::vector<float>& src, int srcSr, int dstSr)
{
    if (src.empty() || srcSr == dstSr)
        return src;

    const double ratio = static_cast<double> (srcSr) / static_cast<double> (dstSr);
    const std::size_t dstLen = std::max<std::size_t> (1u, static_cast<std::size_t> (std::llround (static_cast<double> (src.size()) / ratio)));
    std::vector<float> dst (dstLen, 0.0f);

    const double cutoff = std::min (0.48, 0.48 * static_cast<double> (dstSr) / static_cast<double> (srcSr));
    constexpr int kHalfTap = 12;
    constexpr double kPiD = 3.14159265358979323846;

    for (std::size_t j = 0; j < dstLen; ++j)
    {
        const double center = static_cast<double> (j) * ratio;
        const int base = static_cast<int> (std::floor (center));
        const int k0 = std::max (0, base - kHalfTap);
        const int k1 = std::min (static_cast<int> (src.size()) - 1, base + kHalfTap + 1);
        double acc = 0.0;
        double wsum = 0.0;
        for (int k = k0; k <= k1; ++k)
        {
            const double d = static_cast<double> (k) - center;
            const double sinc = (std::fabs (d) < 1.0e-9)
                ? (2.0 * cutoff)
                : (std::sin (2.0 * kPiD * cutoff * d) / (kPiD * d));
            const double win = 0.54 + 0.46 * std::cos (kPiD * d / static_cast<double> (kHalfTap + 1));
            const double w = sinc * win;
            acc += static_cast<double> (src[static_cast<std::size_t> (k)]) * w;
            wsum += w;
        }
        dst[j] = (std::fabs (wsum) > 1.0e-9) ? static_cast<float> (acc / wsum) : 0.0f;
    }
    return dst;
}

/**
 * Fits a single exponential decay constant envTauSec to the signal RMS envelope,
 * applies pre-VCA de-emphasis capped at envMaxGain, and quantizes to signed `bits`-bit codes.
 * Preserves full 6-bit resolution deep into the cymbal/hat tail (matching pre-VCA 909 EPROMs).
 */
inline GeneratedRomTable encodePreVca (const std::string& suffix,
                                       const std::vector<float>& input,
                                       float sampleRate,
                                       float fixedEnvTauSec,
                                       int bits)
{
    // Signed `bits`-bit codes in [-2^(bits-1), 2^(bits-1) - 1]; 6 bits gives the 909 range [-32, 31].
    const int maxCode = (1 << (bits - 1)) - 1;
    GeneratedRomTable tbl;
    tbl.symbolSuffix = suffix;
    tbl.sampleRate = sampleRate;
    tbl.bitDepth = static_cast<std::uint8_t> (bits);
    tbl.fullScale = static_cast<float> (maxCode);

    if (input.empty())
        return tbl;

    // Trim leading dead silence (< -86 dB relative to peak).
    float origPeak = 0.0f;
    for (const float v : input)
        origPeak = std::max (origPeak, std::fabs (v));
    if (origPeak < 1.0e-9f)
        return tbl;

    const float thresh = origPeak * 5.0e-4f;
    std::size_t startIdx = 0u;
    while (startIdx + 1u < input.size() && std::fabs (input[startIdx]) < thresh)
        ++startIdx;
    // Keep 2 samples of pre-onset margin so the very first transient edge is intact.
    if (startIdx >= 2u)
        startIdx -= 2u;

    const std::size_t n = input.size() - startIdx;
    std::vector<float> trimmed (input.begin() + static_cast<std::ptrdiff_t> (startIdx), input.end());

    // Normalize trimmed signal to unit peak so ON and OFF modes share identical gain staging.
    const float invOrigPeak = 1.0f / origPeak;
    for (float& v : trimmed)
        v *= invOrigPeak;

    // Fit exponential decay tau if not explicitly provided.
    float tauSec = fixedEnvTauSec;
    if (tauSec <= 0.0f)
    {
        const std::size_t win = std::max<std::size_t> (16u, static_cast<std::size_t> (sampleRate * 0.020f));
        const std::size_t startFit = static_cast<std::size_t> (sampleRate * 0.030f);
        const std::size_t endFit = std::min (n, static_cast<std::size_t> (static_cast<double> (n) * 0.78));
        double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
        int cnt = 0;
        for (std::size_t i = startFit; i + win <= endFit; i += win)
        {
            double sq = 0.0;
            for (std::size_t k = 0; k < win; ++k)
                sq += static_cast<double> (trimmed[i + k]) * static_cast<double> (trimmed[i + k]);
            const double rms = std::sqrt (sq / static_cast<double> (win));
            if (rms > 1.0e-3) // within -60 dB of unit peak
            {
                const double t = (static_cast<double> (i) + 0.5 * static_cast<double> (win)) / static_cast<double> (sampleRate);
                const double y = std::log (rms);
                sx += t;
                sy += y;
                sxx += t * t;
                sxy += t * y;
                ++cnt;
            }
        }
        if (cnt >= 3)
        {
            const double denom = static_cast<double> (cnt) * sxx - sx * sx;
            if (denom > 1.0e-12)
            {
                const double slope = (static_cast<double> (cnt) * sxy - sx * sy) / denom;
                if (slope < -0.5) // faster than 2s tau -> apply pre-VCA de-emphasis
                    tauSec = static_cast<float> (std::clamp (-1.0 / slope, 0.04, 2.0));
            }
        }
        else
        {
            // Short samples (e.g. 70 ms shaker) do not fit 3 x 20 ms windows after 30 ms; fit with finer windows so
            // 8-bit quantization preserves their tail instead of snapping to zero at -48 dBFS.
            const std::size_t shortWin = std::max<std::size_t> (16u, static_cast<std::size_t> (sampleRate * 0.006f));
            const std::size_t shortStart = std::min (n, static_cast<std::size_t> (sampleRate * 0.018f));
            const std::size_t shortEnd = std::min (n, static_cast<std::size_t> (static_cast<double> (n) * 0.85));
            double ssx = 0.0, ssy = 0.0, ssxx = 0.0, ssxy = 0.0;
            int scnt = 0;
            for (std::size_t i = shortStart; i + shortWin <= shortEnd; i += shortWin)
            {
                double sq = 0.0;
                for (std::size_t k = 0; k < shortWin; ++k)
                    sq += static_cast<double> (trimmed[i + k]) * static_cast<double> (trimmed[i + k]);
                const double rms = std::sqrt (sq / static_cast<double> (shortWin));
                if (rms > 1.0e-3)
                {
                    const double t = (static_cast<double> (i) + 0.5 * static_cast<double> (shortWin)) / static_cast<double> (sampleRate);
                    const double y = std::log (rms);
                    ssx += t;
                    ssy += y;
                    ssxx += t * t;
                    ssxy += t * y;
                    ++scnt;
                }
            }
            if (scnt >= 3)
            {
                const double denom = static_cast<double> (scnt) * ssxx - ssx * ssx;
                if (denom > 1.0e-12)
                {
                    const double slope = (static_cast<double> (scnt) * ssxy - ssx * ssy) / denom;
                    if (slope < -0.5)
                        tauSec = static_cast<float> (std::clamp (-1.0 / slope, 0.012, 2.0));
                }
            }
        }
    }

    constexpr float kMaxDeEmphGain = 100.0f; // +40 dB cap
    std::vector<float> deEmph (n, 0.0f);
    float dePeak = 0.0f;
    for (std::size_t i = 0; i < n; ++i)
    {
        float g = 1.0f;
        if (tauSec > 1.0e-4f)
        {
            const float t = static_cast<float> (i) / sampleRate;
            g = std::min (kMaxDeEmphGain, std::exp (t / tauSec));
        }
        const float v = trimmed[i] * g;
        deEmph[i] = v;
        dePeak = std::max (dePeak, std::fabs (v));
    }

    if (dePeak < 1.0e-9f)
        return tbl;

    tbl.envTauSec   = (tauSec > 1.0e-4f) ? tauSec : 0.0f;
    tbl.envMaxGain  = (tauSec > 1.0e-4f) ? kMaxDeEmphGain : 1.0f;
    tbl.nominalGain = dePeak; // undoes 1/dePeak normalization so reconstructed peak == 1.0f

    tbl.samples.resize (n);
    const float quantScale = tbl.fullScale / dePeak;
    for (std::size_t i = 0; i < n; ++i)
    {
        const int q = std::clamp (static_cast<int> (std::lround (deEmph[i] * quantScale)), -maxCode - 1, maxCode);
        tbl.samples[i] = static_cast<std::int16_t> (q);
    }

    return tbl;
}

/** The 909 tables: 6 bits. */
inline GeneratedRomTable encodePreVca6Bit (const std::string& suffix,
                                           const std::vector<float>& input,
                                           float sampleRate,
                                           float fixedEnvTauSec = 0.0f)
{
    return encodePreVca (suffix, input, sampleRate, fixedEnvTauSec, 6);
}

/** Core 6-bit metallic cymbal/hat ROM table synthesizer (REZA_ROMS_DIR=OFF). */
inline GeneratedRomTable synthesizeRomTable (const std::string& suffix,
                                             float durationMs,
                                             float sr,
                                             float envTauMs,
                                             float metalGain,
                                             float noiseGain,
                                             float bpHz,
                                             float bpQ,
                                             float hpHz,
                                             float lpHz,
                                             float attackPeakMs,
                                             std::uint32_t seedVal,
                                             const std::array<float, 6>& freqs)
{
    durationMs   = std::clamp (durationMs, 100.0f, 2000.0f);
    sr           = std::clamp (sr, 22050.0f, 48000.0f);
    envTauMs     = std::clamp (envTauMs, 20.0f, 1200.0f);
    attackPeakMs = std::clamp (attackPeakMs, 0.5f, 60.0f);
    seedVal      = std::max<std::uint32_t> (1u, seedVal);

    const std::size_t numSamples = std::max<std::size_t> (256u, static_cast<std::size_t> (std::lround (sr * durationMs * 0.001f)));
    std::vector<float> buf (numSamples, 0.0f);

    dsp::MetallicBank6 metal;
    dsp::NoiseGen noise;
    dsp::SvfFilter bp, hp, lp, noiseHp;
    dsp::ModalCymbalDiffuser diffuser;
    dsp::DcBlocker dc;

    metal.prepare (sr);
    metal.reset (true);
    noise.seed (seedVal);
    bp.prepare (sr);
    hp.prepare (sr);
    lp.prepare (sr);
    noiseHp.prepare (sr);
    diffuser.prepare (sr);
    dc.prepare (sr);

    bp.setParams (bpHz, bpQ);
    hp.setParams (hpHz, 0.72f);
    lp.setParams (lpHz, 0.707f);
    noiseHp.setParams (std::min (bpHz * 0.92f, sr * 0.42f), 0.75f);

    const float tauSec = envTauMs * 0.001f;
    const float attSec = attackPeakMs * 0.001f;

    for (std::size_t i = 0; i < numSamples; ++i)
    {
        const float t = static_cast<float> (i) / sr;
        const float m = metal.next (freqs, 1.0f);
        const float wn = noise.nextWhite();
        const float met = hp.processHP (bp.processBP (m) * 1.25f + m * 0.30f);
        const float air = noiseHp.processHP (wn);
        const float raw = lp.processLP (diffuser.process (met * metalGain + air * noiseGain, 0.52f));

        // Natural cymbal bloom attack + exponential decay so ON and OFF share identical envelope shape.
        const float attEnv = 1.0f - std::exp (-t / std::max (0.0005f, attSec * 0.35f));
        const float decEnv = std::exp (-t / tauSec);
        // Subtle low-mid plate shimmer for realistic lo_edge
        const float body = dc.process (raw * (0.28f + 0.72f * attEnv) * decEnv);
        buf[i] = body;
    }

    return encodePreVca6Bit (suffix, buf, sr, tauSec);
}

/** Synthesizes a 6-bit metallic cymbal/hat ROM table from a 909.xml section (REZA_ROMS_DIR=OFF). */
inline GeneratedRomTable synthesizeRomFromSection (const std::string& suffix,
                                                   const ParsedEngineSection& sec)
{
    const auto& freqArr = sec.arrays.at ("romMetalFreqs");
    const std::array<float, 6> freqs {{
        freqArr[0], freqArr[1], freqArr[2], freqArr[3], freqArr[4], freqArr[5]
    }};
    return synthesizeRomTable (
        suffix,
        sec.params.at ("romDurationMs"),
        sec.params.at ("romSampleRate"),
        sec.params.at ("romEnvTauMs"),
        sec.params.at ("romMetalGain"),
        sec.params.at ("romNoiseGain"),
        sec.params.at ("romBpHz"),
        sec.params.at ("romBpQ"),
        sec.params.at ("romHpHz"),
        sec.params.at ("romLpHz"),
        sec.params.at ("romAttackPeakMs"),
        static_cast<std::uint32_t> (std::max (1.0f, sec.params.at ("romSeed"))),
        freqs);
}

/** Synthesizes the dedicated Closed Hat 6-bit ROM sub-table from <HAT> (REZA_ROMS_DIR=OFF). */
inline GeneratedRomTable synthesizeChatRomFromSection (const std::string& suffix,
                                                       const ParsedEngineSection& sec)
{
    const auto& freqArr = sec.arrays.at ("romMetalFreqs");
    const std::array<float, 6> freqs {{
        freqArr[0], freqArr[1], freqArr[2], freqArr[3], freqArr[4], freqArr[5]
    }};
    return synthesizeRomTable (
        suffix,
        sec.params.at ("chRomDurationMs"),
        sec.params.at ("romSampleRate"),
        sec.params.at ("chRomEnvTauMs"),
        sec.params.at ("romMetalGain"),
        sec.params.at ("romNoiseGain"),
        sec.params.at ("chRomBpHz"),
        sec.params.at ("romBpQ"),
        sec.params.at ("chRomHpHz"),
        sec.params.at ("romLpHz"),
        sec.params.at ("chRomAttackPeakMs"),
        static_cast<std::uint32_t> (std::max (1.0f, sec.params.at ("chRomSeed"))),
        freqs);
}


/** DSP recipe of one 707 table for REZA_ROMS_DIR=OFF: a gliding tone (sine bent toward a
 *  square by synthToneShape, plus an optional second one at synthTone2Ratio), band-passed noise in up to 4 bursts
 *  10 ms apart, and a six-square metal layer. Provisional and untuned: it only has to sound like the
 *  family so a build without WAVs compiles, passes the tests and keeps the same state. */
inline GeneratedRomTable synthesizeRom707FromSection (const std::string& suffix, const ParsedEngineSection& sec,
                                                      float sr = 25000.0f)
{
    const auto p = [&sec] (const char* name) { return sec.params.at (name); };
    const float toneHz = std::max (0.0f, p ("synthToneHz"));
    const float toneEndHz = std::max (1.0f, p ("synthToneEndHz"));
    const float pitchSec = std::max (0.0005f, p ("synthPitchMs") * 0.001f);
    const float toneSec = std::max (0.0005f, p ("synthToneMs") * 0.001f);
    const float shape = std::clamp (p ("synthToneShape"), 0.0f, 1.0f);
    const float tone2 = std::max (0.0f, p ("synthTone2Ratio"));
    const float noiseMix = std::max (0.0f, p ("synthNoiseMix"));
    const float noiseSec = std::max (0.0005f, p ("synthNoiseMs") * 0.001f);
    const int bursts = std::clamp (static_cast<int> (std::lround (p ("synthNoiseBursts"))), 1, 4);
    const float metalMix = std::max (0.0f, p ("synthMetalMix"));
    // Long enough for every layer to reach about -60 dB, so the table never ends on a cliff.
    const float slowestMs = std::max (toneHz > 0.0f ? toneSec : 0.0f, noiseSec) * 1000.0f;
    const float lengthMs = std::clamp (std::max (p ("synthLengthMs"), 7.0f * slowestMs), 50.0f, 2000.0f);

    const std::size_t n = std::max<std::size_t> (256u, static_cast<std::size_t> (std::lround (sr * lengthMs * 0.001f)));
    std::vector<float> buf (n, 0.0f);

    dsp::NoiseGen noise;
    noise.seed (std::max<std::uint32_t> (1u, static_cast<std::uint32_t> (std::max (1.0f, p ("synthSeed")))));
    dsp::SvfFilter noiseBp, metalHp;
    noiseBp.prepare (sr);
    metalHp.prepare (sr);
    noiseBp.setParams (std::min (p ("synthNoiseBpHz"), sr * 0.42f), 0.8f);
    metalHp.setParams (std::min (6500.0f, sr * 0.42f), 0.72f);
    dsp::MetallicBank6 metal;
    metal.prepare (sr);
    metal.reset (true);
    static constexpr std::array<float, 6> kMetalHz {{ 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f }};
    const std::array<float, 6> metalFreqs {{ kMetalHz[0] * 2.0f, kMetalHz[1] * 2.0f, kMetalHz[2] * 2.0f,
                                             kMetalHz[3] * 2.0f, kMetalHz[4] * 2.0f, kMetalHz[5] * 2.0f }};

    constexpr double kTwoPi = 6.28318530717958647692;
    double ph1 = 0.0, ph2 = 0.0;
    const float drive = 1.0f + shape * 7.0f;
    const float driveNorm = 1.0f / std::tanh (drive);
    for (std::size_t i = 0; i < n; ++i)
    {
        const float t = static_cast<float> (i) / sr;
        float y = 0.0f;
        if (toneHz > 0.0f)
        {
            const float f = toneEndHz + (toneHz - toneEndHz) * std::exp (-t / pitchSec);
            ph1 += kTwoPi * static_cast<double> (f / sr);
            ph2 += kTwoPi * static_cast<double> (f * tone2 / sr);
            float osc = std::tanh (drive * static_cast<float> (std::sin (ph1))) * driveNorm;
            if (tone2 > 0.0f)
                osc = 0.5f * (osc + std::tanh (drive * static_cast<float> (std::sin (ph2))) * driveNorm);
            y += osc * std::exp (-t / toneSec);
        }
        float burstEnv = 0.0f;
        for (int b = 0; b < bursts; ++b)
        {
            const float tb = t - 0.010f * static_cast<float> (b);
            if (tb >= 0.0f)
                burstEnv = std::max (burstEnv, std::exp (-tb / (b + 1 < bursts ? 0.004f : noiseSec)));
        }
        const float wn = noise.nextWhite();
        y += noiseMix * noiseBp.processBP (wn) * 2.0f * burstEnv;
        if (metalMix > 0.0f)
            y += metalMix * metalHp.processHP (metal.next (metalFreqs, 1.0f)) * std::exp (-t / noiseSec);
        buf[i] = y;
    }
    // Raised-cosine fade over the last 15 %: the end of the table is silent whatever the recipe.
    const std::size_t fadeLen = std::max<std::size_t> (16u, n * 15u / 100u);
    for (std::size_t k = 0; k < fadeLen; ++k)
        buf[n - 1u - k] *= 0.5f - 0.5f * std::cos (3.14159265f * static_cast<float> (k) / static_cast<float> (fadeLen));
    return encodePreVca (suffix, buf, sr, 0.0f, 8);
}

} // namespace rom_gen_detail

inline constexpr std::size_t kNumRomTables909 = 4u;

/** Loads <dir>/{chat,hat,crash,ride}.wav and encodes them to 6-bit pre-VCA RomTables. */
inline bool loadRoms909 (const std::filesystem::path& romDir,
                              std::array<GeneratedRomTable, kNumRomTables909>& outTables,
                              std::string& error)
{
    struct Spec { const char* file; const char* suffix; };
    static constexpr std::array<Spec, kNumRomTables909> kSpecs {{
        { "chat.wav",  "909Chat"  },
        { "hat.wav",   "909Hat"   },
        { "crash.wav", "909Crash" },
        { "ride.wav",  "909Ride"  }
    }};

    for (std::size_t i = 0; i < kSpecs.size(); ++i)
    {
        std::vector<float> mono;
        int sr = 0;
        if (! rom_gen_detail::readWavMono (romDir / kSpecs[i].file, mono, sr, error))
            return false;

        // Cap ROM rate at 48 kHz (leaves 48 kHz WAVs bit-exact without resampling ringing).
        const int targetSr = (sr > 48000) ? 48000 : sr;
        if (sr != targetSr)
            mono = rom_gen_detail::resampleMono (mono, sr, targetSr);

        outTables[i] = rom_gen_detail::encodePreVca6Bit (kSpecs[i].suffix, mono, static_cast<float> (targetSr));
        if (outTables[i].samples.empty())
        {
            error = "encoded ROM table is empty for " + std::string (kSpecs[i].file);
            return false;
        }
    }
    return true;
}

/** Synthesizes all four 6-bit 909 ROM tables from library/engines/909.xml. */
inline void synthesizeRoms909 (const ParsedEngine909& engine,
                               std::array<GeneratedRomTable, kNumRomTables909>& outTables)
{
    const auto& hatSec = engine.sections.at ("HAT");
    outTables[0] = rom_gen_detail::synthesizeChatRomFromSection ("909Chat", hatSec);
    outTables[1] = rom_gen_detail::synthesizeRomFromSection     ("909Hat",   hatSec);
    outTables[2] = rom_gen_detail::synthesizeRomFromSection     ("909Crash", engine.sections.at ("CRASH"));
    outTables[3] = rom_gen_detail::synthesizeRomFromSection     ("909Ride",  engine.sections.at ("RIDE"));
}

/** WAV of each 707 table, in the order of kEngine707Sections. */
inline constexpr std::array<const char*, kNumRomTables707> kRomFiles707 {{
    "bd_n36.wav", "bd_n35.wav", "sd_n38.wav", "sd_n40.wav", "clap_n39.wav", "rim_n37.wav",
    "lt_n41.wav", "mt_n45.wav", "ht_n48.wav", "chh_n42.wav", "ohh_n46.wav", "crash_n49.wav",
    "ride_n51.wav", "cow_n56.wav", "tamb_n54.wav"
}};

/** Symbol suffix of a 707 table: kRom707<Suffix> (KICKA -> KickA, CH -> Ch, LOWTOM -> LowTom). */
inline std::string romSuffix707 (std::size_t index)
{
    static constexpr std::array<const char*, kNumRomTables707> kSuffixes {{
        "KickA", "KickB", "SnareA", "SnareB", "Clap", "Rim", "LowTom", "MidTom", "HighTom",
        "Ch", "Oh", "Crash", "Ride", "Cowbell", "Shaker"
    }};
    return std::string ("707") + kSuffixes[index];
}

/** Loads the 15 707 WAVs from <dir> and encodes them to 8-bit pre-VCA tables. */
inline bool loadRoms707 (const std::filesystem::path& romDir,
                              std::array<GeneratedRomTable, kNumRomTables707>& outTables,
                              std::string& error)
{
    for (std::size_t i = 0; i < kNumRomTables707; ++i)
    {
        std::vector<float> mono;
        int sr = 0;
        if (! rom_gen_detail::readWavMono (romDir / kRomFiles707[i], mono, sr, error))
            return false;
        const int targetSr = (sr > 48000) ? 48000 : sr;
        if (sr != targetSr)
            mono = rom_gen_detail::resampleMono (mono, sr, targetSr);
        outTables[i] = rom_gen_detail::encodePreVca (romSuffix707 (i), mono, static_cast<float> (targetSr), 0.0f, 8);
        if (outTables[i].samples.empty())
        {
            error = "encoded ROM table is empty for " + std::string (kRomFiles707[i]);
            return false;
        }
    }
    return true;
}

/** Synthesizes the 15 707 tables from library/engines/707.xml (REZA_ROMS_DIR=OFF). */
inline void synthesizeRoms707 (const ParsedEngine& engine, std::array<GeneratedRomTable, kNumRomTables707>& outTables)
{
    for (std::size_t i = 0; i < kNumRomTables707; ++i)
        outTables[i] = rom_gen_detail::synthesizeRom707FromSection (romSuffix707 (i),
                                                                    engine.sections.at (kEngine707Sections[i].xmlTag));
}

/** Renders build/generated/RezaEngineRoms.h: the 909 tables (kRom909Chat, kRom909Hat, kRom909Crash, kRom909Ride)
 *  and the 707 ones (kRom707KickA ... kRom707Shaker). */
inline std::string renderEngineRomsHeader (const std::array<GeneratedRomTable, kNumRomTables909>& tables909,
                                           const std::array<GeneratedRomTable, kNumRomTables707>& tables707,
                                           bool usedWavRoms)
{
    std::vector<GeneratedRomTable> tables (tables909.begin(), tables909.end());
    for (const auto& t : tables707)
        tables.push_back (t);

    std::ostringstream o;
    o << "#pragma once\n"
      << "// Generated by reza_library_gen (" << (usedWavRoms ? "ROM WAVs" : "DSP synthesis")
      << "). DO NOT EDIT.\n\n"
      << "#include \"engines/RomPlayer.h\"\n\n"
      << "#include <cstdint>\n\n"
      << "namespace reza::dsp\n{\n\n"
      << "inline constexpr bool kRezaRomWavsEmbedded = " << (usedWavRoms ? "true" : "false") << ";\n";

    for (const auto& t : tables)
    {
        o << "\ninline constexpr std::int16_t kRom" << t.symbolSuffix << "Data[" << t.samples.size() << "] = {";
        for (std::size_t i = 0; i < t.samples.size(); ++i)
        {
            if (i % 24u == 0u)
                o << "\n    ";
            else
                o << ' ';
            o << t.samples[i] << ',';
        }
        o << "\n};\n\n";

        o << "inline constexpr RomTable kRom" << t.symbolSuffix << " {\n"
          << "    kRom" << t.symbolSuffix << "Data,\n"
          << "    " << t.samples.size() << "u,\n"
          << "    " << rom_gen_detail::romFloatLiteral (t.sampleRate) << ",\n"
          << "    " << static_cast<unsigned> (t.bitDepth) << "u,\n"
          << "    " << rom_gen_detail::romFloatLiteral (t.fullScale) << ",\n"
          << "    " << rom_gen_detail::romFloatLiteral (t.nominalGain) << ",\n"
          << "    " << rom_gen_detail::romFloatLiteral (t.envTauSec) << ",\n"
          << "    " << rom_gen_detail::romFloatLiteral (t.envMaxGain) << "\n"
          << "};\n";
    }

    o << "\n} // namespace reza::dsp\n";
    return o.str();
}

} // namespace reza::audit
