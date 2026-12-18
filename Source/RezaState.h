#pragma once

// Strict XML serialization and deserialization for Reza state (<REZA version="17">).
// Pure C++17 (no JUCE dependency). Message-thread / non-realtime use only.

#include "RezaParams.h"
#include "dsp/CcMap.h"

#include <string>
#include <vector>

namespace reza
{

inline constexpr int kStateVersion = 17;
inline constexpr int kVoiceStateVersion = 6;

/**
 * Controller settings stored next to the kit but not part of it: the voice the CC map points at and the
 * CC map itself. Neutral defaults (voice 0, empty map) are what kits and library files carry.
 */
struct CcSettings
{
    int ccVoice = 0;
    std::vector<dsp::CcEntry> entries;
};

/** Serializes a KitSnapshot and kit name into strict <REZA version="17"> XML. The CC map is written as <CCMAP> when not empty. */
std::string serializeStateXml (const KitSnapshot& snap, const std::string& kitName = "Reza Signature",
                               const CcSettings& cc = {});

/**
 * Strictly parses and validates <REZA version="17"> XML.
 * On any error (wrong version, missing/duplicate elements or attributes, non-finite or out-of-range values),
 * returns false and leaves outSnap, outKitName and outCc completely untouched.
 * `ccvoice` (0..15) is required in <GLOBAL>; <CCMAP> is optional (absent = empty map) and holds up to 32 unique
 * <CC cc kind param/> entries. `outCc` may be null when the caller does not take the controller settings.
 */
bool deserializeStateXml (const std::string& xml, KitSnapshot& outSnap, std::string& outKitName,
                          CcSettings* outCc = nullptr);

/** Serializes a single VoiceSnapshot into strict <REZA_VOICE version="4"> XML (.rezavoice). */
std::string serializeVoiceXml (const VoiceSnapshot& voice,
                               const std::string& presetName = "Init Voice",
                               int sourceVoice = -1);

/**
 * Strictly parses and validates <REZA_VOICE version="4"> XML (.rezavoice).
 * Requires <SYNTH>, <GEAR> and <SCULPT>; <SAMPLE> is optional (defaults to disabled/empty if omitted).
 * On any error (wrong version, missing/duplicate elements or attributes, non-finite or out-of-range values),
 * returns false and leaves outVoice and outPresetName completely untouched.
 */
bool deserializeVoiceXml (const std::string& xml, VoiceSnapshot& outVoice, std::string& outPresetName);

} // namespace reza
