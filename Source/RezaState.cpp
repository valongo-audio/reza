#include "RezaState.h"
#include "RezaXml.h"

#include <array>
#include <cstddef>
#include <locale>
#include <sstream>
#include <string>

namespace reza
{
using namespace xml;

namespace
{
/** Parses the <CC .../> children of a non-self-closing <CCMAP> up to </CCMAP> and validates them. */
bool parseCcMapBody (MiniXmlParser& parser, std::vector<dsp::CcEntry>& out)
{
    for (;;)
    {
        XmlTag tag;
        if (! parser.parseNextTag (tag))
            return false;

        if (tag.isClosing)
            return tag.name == "CCMAP";

        if (tag.name != "CC" || ! tag.isSelfClosing)
            return false;
        if (static_cast<int> (out.size()) >= dsp::kMaxCcMappings)
            return false;

        int cc = 0;
        int param = 0;
        if (! requireIntAttr (tag, "cc", 0, 127, cc) || ! requireIntAttr (tag, "param", 0, 0x7FFF, param))
            return false;

        const auto kindIt = tag.attrs.find ("kind");
        if (kindIt == tag.attrs.end() || (kindIt->second != "v" && kindIt->second != "m"))
            return false;
        const dsp::CcKind kind = kindIt->second == "m" ? dsp::CcKind::Master : dsp::CcKind::Voice;

        const dsp::CcEntry entry { cc, kind, param };
        if (! dsp::CcMap::isValid (entry))
            return false;

        for (const auto& other : out) // one CC -> one destination and one destination <- one CC
            if (other.cc == cc || (other.kind == kind && other.param == param))
                return false;

        out.push_back (entry);
    }
}
} // namespace

std::string serializeStateXml (const KitSnapshot& snap, const std::string& kitName, const CcSettings& cc, bool unfiled,
                               const std::string& kitFile)
{
    std::ostringstream oss;
    oss.imbue (std::locale::classic());

    oss << "<REZA version=\"" << kStateVersion << "\">\n";
    oss << "  <GLOBAL midiChannel=\"" << snap.midiChannel
        << "\" kitName=\"" << escapeXmlAttr (kitName)
        << "\" ccvoice=\"" << cc.ccVoice << '"';
    if (unfiled)
        oss << " unfiled=\"1\"";
    if (! kitFile.empty())
        oss << " kitFile=\"" << escapeXmlAttr (kitFile) << '"';
    oss << "/>\n";

    if (! cc.entries.empty())
    {
        oss << "  <CCMAP>\n";
        for (const auto& e : cc.entries)
            oss << "    <CC cc=\"" << e.cc << "\" kind=\"" << (e.kind == dsp::CcKind::Master ? 'm' : 'v')
                << "\" param=\"" << e.param << "\"/>\n";
        oss << "  </CCMAP>\n";
    }

    oss << "  <MASTER";
    for (int i = 0; i < kMasterParams; ++i)
    {
        const auto p = static_cast<MasterParam> (i);
        const auto& desc = kMasterParamDescs[static_cast<std::size_t> (i)];
        const float val = snap.values[static_cast<std::size_t> (masterParamIndex (p))];
        oss << ' ' << desc.suffix << "=\"" << formatFloat (val) << '"';
    }
    oss << "/>\n";

    for (int v = 0; v < kNumVoices; ++v)
    {
        const auto vu = static_cast<std::size_t> (v);
        oss << "  <VOICE index=\"" << v
            << "\" midiNote=\"" << snap.midiNotes[vu]
            << "\" chokeGroup=\"" << snap.chokeGroups[vu]
            << "\" outputBus=\"" << snap.outputBuses[vu]
            << "\" samplePath=\"" << escapeXmlAttr (snap.samplePaths[vu]) << '"';

        // kParamsPerVoice only covers `model` while kHasModelParam, so the attribute is written only then.
        for (int p = 0; p < kParamsPerVoice; ++p)
        {
            const auto vp = static_cast<VoiceParam> (p);
            const auto& desc = kVoiceParamDescs[static_cast<std::size_t> (p)];
            const float val = snap.values[static_cast<std::size_t> (voiceParamIndex (v, vp))];
            oss << ' ' << desc.suffix << "=\"" << formatFloat (val) << '"';
        }
        oss << "/>\n";
    }

    oss << "</REZA>\n";
    return oss.str();
}

bool deserializeStateXml (const std::string& xml, KitSnapshot& outSnap, std::string& outKitName, CcSettings* outCc, bool* outUnfiled, std::string* outKitFile)
{
    MiniXmlParser parser (xml);

    // 1. Root tag must be <REZA version="1"> (not self-closing, not closing)
    XmlTag rootTag;
    if (! parser.parseNextTag (rootTag))
        return false;
    if (rootTag.isClosing || rootTag.isSelfClosing || rootTag.name != "REZA")
        return false;

    int version = 0;
    if (! requireIntAttr (rootTag, "version", kStateVersion, kStateVersion, version))
        return false;

    KitSnapshot tempSnap = KitSnapshot::makeDefault();
    std::string tempKitName;
    std::string tempKitFile;

    bool seenGlobal = false;
    bool seenMaster = false;
    bool seenCcMap = false;
    CcSettings tempCc;
    int tempUnfiled = 0;
    std::array<bool, kNumVoices> seenVoices {};

    // 2. Parse children until </REZA>
    for (;;)
    {
        XmlTag tag;
        if (! parser.parseNextTag (tag))
            return false;

        if (tag.isClosing)
        {
            if (tag.name != "REZA")
                return false;
            break;
        }

        if (tag.name == "CCMAP")
        {
            if (seenCcMap)
                return false;
            seenCcMap = true;
            if (! tag.isSelfClosing && ! parseCcMapBody (parser, tempCc.entries))
                return false;
            continue;
        }

        // If a child element is not self-closing, it must be immediately closed (e.g. <GLOBAL ...></GLOBAL>).
        if (! tag.isSelfClosing)
        {
            XmlTag closeTag;
            if (! parser.parseNextTag (closeTag) || ! closeTag.isClosing || closeTag.name != tag.name)
                return false;
        }

        if (tag.name == "GLOBAL")
        {
            if (seenGlobal)
                return false;

            int midiCh = 0;
            if (! requireIntAttr (tag, "midiChannel", 0, 16, midiCh))
                return false;

            const auto kitIt = tag.attrs.find ("kitName");
            if (kitIt == tag.attrs.end())
                return false;

            int ccVoice = 0;
            if (! requireIntAttr (tag, "ccvoice", 0, kNumVoices - 1, ccVoice))
                return false;

            if (tag.attrs.find ("unfiled") != tag.attrs.end()
                && ! requireIntAttr (tag, "unfiled", 0, 1, tempUnfiled))
                return false;

            tempSnap.midiChannel = midiCh;
            tempCc.ccVoice = ccVoice;
            tempKitName = kitIt->second;
            if (const auto fileIt = tag.attrs.find ("kitFile"); fileIt != tag.attrs.end())
                tempKitFile = fileIt->second;
            seenGlobal = true;
        }
        else if (tag.name == "MASTER")
        {
            if (seenMaster)
                return false;

            for (int i = 0; i < kMasterParams; ++i)
            {
                const auto p = static_cast<MasterParam> (i);
                const auto& desc = kMasterParamDescs[static_cast<std::size_t> (i)];
                float val = 0.0f;
                if (! requireFloatAttr (tag, desc.suffix, desc.minVal, desc.maxVal, val))
                    return false;
                tempSnap.values[static_cast<std::size_t> (masterParamIndex (p))] = val;
            }
            seenMaster = true;
        }
        else if (tag.name == "VOICE")
        {
            int idx = -1;
            if (! requireIntAttr (tag, "index", 0, kNumVoices - 1, idx))
                return false;

            const auto vu = static_cast<std::size_t> (idx);
            if (seenVoices[vu])
                return false;

            int note = 0;
            int choke = 0;
            int bus = 0;
            if (! requireIntAttr (tag, "midiNote", 0, 127, note))
                return false;
            if (! requireIntAttr (tag, "chokeGroup", 0, kMaxChokeGroup, choke))
                return false;
            if (! requireIntAttr (tag, "outputBus", 0, kNumVoices, bus))
                return false;

            tempSnap.midiNotes[vu]   = note;
            tempSnap.chokeGroups[vu] = choke;
            tempSnap.outputBuses[vu] = bus;

            const auto spIt = tag.attrs.find ("samplePath");
            if (spIt != tag.attrs.end())
                tempSnap.samplePaths[vu] = spIt->second;
            else
                tempSnap.samplePaths[vu].clear();

            for (int p = 0; p < kParamsPerVoice; ++p)
            {
                const auto vp = static_cast<VoiceParam> (p);
                const auto& desc = kVoiceParamDescs[static_cast<std::size_t> (p)];
                float val = 0.0f;
                if (! requireFloatAttr (tag, desc.suffix, desc.minVal, desc.maxVal, val))
                    return false;
                tempSnap.values[static_cast<std::size_t> (voiceParamIndex (idx, vp))] = val;
            }

            seenVoices[vu] = true;
        }
        else
        {
            return false;
        }
    }

    // 3. Reject trailing garbage
    if (! parser.skipPrologAndComments() || ! parser.atEnd())
        return false;

    // 4. Verify completeness and snapshot invariants
    if (! seenGlobal || ! seenMaster)
        return false;
    for (int v = 0; v < kNumVoices; ++v)
    {
        if (! seenVoices[static_cast<std::size_t> (v)])
            return false;
    }

    if (! tempSnap.isValid())
        return false;

    // Commit only after full validation succeeds
    outSnap = tempSnap;
    outKitName = std::move (tempKitName);
    if (outCc != nullptr)
        *outCc = std::move (tempCc);
    if (outKitFile != nullptr)
        *outKitFile = tempKitFile;
    if (outUnfiled != nullptr)
        *outUnfiled = tempUnfiled != 0;
    return true;
}

std::string serializeVoiceXml (const VoiceSnapshot& voice,
                               const std::string& presetName,
                               int sourceVoice)
{
    std::ostringstream oss;
    oss.imbue (std::locale::classic());

    oss << "<REZA_VOICE version=\"" << kVoiceStateVersion
        << "\" name=\"" << escapeXmlAttr (presetName) << '"';
    if (sourceVoice >= 0 && sourceVoice < kNumVoices)
        oss << " sourceVoice=\"" << sourceVoice << '"';
    oss << ">\n";

    oss << "  <SYNTH";
    for (std::size_t i = 0; i < kVoiceSynthParams.size(); ++i)
    {
        const auto& desc = kVoiceParamDescs[static_cast<std::size_t> (kVoiceSynthParams[i])];
        oss << ' ' << desc.suffix << "=\"" << formatFloat (voice.synthValues[i]) << '"';
    }
    oss << "/>\n";

    oss << "  <GEAR";
    for (std::size_t i = 0; i < kVoiceGearParams.size(); ++i)
    {
        const auto& desc = kVoiceParamDescs[static_cast<std::size_t> (kVoiceGearParams[i])];
        oss << ' ' << desc.suffix << "=\"" << formatFloat (voice.gearValues[i]) << '"';
    }
    oss << "/>\n";

    oss << "  <SCULPT";
    for (std::size_t i = 0; i < kVoiceSculptParams.size(); ++i)
    {
        const auto& desc = kVoiceParamDescs[static_cast<std::size_t> (kVoiceSculptParams[i])];
        oss << ' ' << desc.suffix << "=\"" << formatFloat (voice.sculptValues[i]) << '"';
    }
    oss << "/>\n";

    oss << "  <SAMPLE samplePath=\"" << escapeXmlAttr (voice.samplePath) << '"';
    for (std::size_t i = 0; i < kVoiceSampleParams.size(); ++i)
    {
        const auto& desc = kVoiceParamDescs[static_cast<std::size_t> (kVoiceSampleParams[i])];
        oss << ' ' << desc.suffix << "=\"" << formatFloat (voice.sampleValues[i]) << '"';
    }
    oss << "/>\n";

    oss << "</REZA_VOICE>\n";
    return oss.str();
}

bool deserializeVoiceXml (const std::string& xml, VoiceSnapshot& outVoice, std::string& outPresetName)
{
    MiniXmlParser parser (xml);

    XmlTag rootTag;
    if (! parser.parseNextTag (rootTag))
        return false;
    if (rootTag.isClosing || rootTag.isSelfClosing || rootTag.name != "REZA_VOICE")
        return false;

    int version = 0;
    if (! requireIntAttr (rootTag, "version", kVoiceStateVersion, kVoiceStateVersion, version))
        return false;

    const auto nameIt = rootTag.attrs.find ("name");
    if (nameIt == rootTag.attrs.end())
        return false;

    if (const auto srcIt = rootTag.attrs.find ("sourceVoice"); srcIt != rootTag.attrs.end())
    {
        int srcIdx = -1;
        if (! parseStrictInt (srcIt->second, srcIdx) || srcIdx < 0 || srcIdx >= kNumVoices)
            return false;
    }

    VoiceSnapshot tempVoice = VoiceSnapshot::makeDefault();
    std::string tempName = nameIt->second;

    bool seenSynth = false;
    bool seenGear = false;
    bool seenSculpt = false;
    bool seenSample = false;

    for (;;)
    {
        XmlTag tag;
        if (! parser.parseNextTag (tag))
            return false;

        if (tag.isClosing)
        {
            if (tag.name != "REZA_VOICE")
                return false;
            break;
        }

        if (! tag.isSelfClosing)
        {
            XmlTag closeTag;
            if (! parser.parseNextTag (closeTag) || ! closeTag.isClosing || closeTag.name != tag.name)
                return false;
        }

        if (tag.name == "SYNTH")
        {
            if (seenSynth)
                return false;
            for (std::size_t i = 0; i < kVoiceSynthParams.size(); ++i)
            {
                const auto& desc = kVoiceParamDescs[static_cast<std::size_t> (kVoiceSynthParams[i])];
                float val = 0.0f;
                if (! requireFloatAttr (tag, desc.suffix, desc.minVal, desc.maxVal, val))
                    return false;
                tempVoice.synthValues[i] = val;
            }
            seenSynth = true;
        }
        else if (tag.name == "GEAR")
        {
            if (seenGear)
                return false;
            for (std::size_t i = 0; i < kVoiceGearParams.size(); ++i)
            {
                const auto& desc = kVoiceParamDescs[static_cast<std::size_t> (kVoiceGearParams[i])];
                float val = 0.0f;
                if (! requireFloatAttr (tag, desc.suffix, desc.minVal, desc.maxVal, val))
                    return false;
                tempVoice.gearValues[i] = val;
            }
            seenGear = true;
        }
        else if (tag.name == "SCULPT")
        {
            if (seenSculpt)
                return false;
            for (std::size_t i = 0; i < kVoiceSculptParams.size(); ++i)
            {
                const auto& desc = kVoiceParamDescs[static_cast<std::size_t> (kVoiceSculptParams[i])];
                float val = 0.0f;
                if (! requireFloatAttr (tag, desc.suffix, desc.minVal, desc.maxVal, val))
                    return false;
                tempVoice.sculptValues[i] = val;
            }
            seenSculpt = true;
        }
        else if (tag.name == "SAMPLE")
        {
            if (seenSample)
                return false;
            const auto spIt = tag.attrs.find ("samplePath");
            if (spIt != tag.attrs.end())
                tempVoice.samplePath = spIt->second;
            else
                tempVoice.samplePath.clear();

            for (std::size_t i = 0; i < kVoiceSampleParams.size(); ++i)
            {
                const auto vp = kVoiceSampleParams[i];
                const auto& desc = kVoiceParamDescs[static_cast<std::size_t> (vp)];
                const bool isLegacyRequired = (vp == VoiceParam::SampleMix
                                            || vp == VoiceParam::SamplePitch
                                            || vp == VoiceParam::SampleStart
                                            || vp == VoiceParam::SampleDecay);
                if (! isLegacyRequired && tag.attrs.find (desc.suffix) == tag.attrs.end())
                {
                    tempVoice.sampleValues[i] = desc.defaultVal;
                    continue;
                }
                float val = 0.0f;
                if (! requireFloatAttr (tag, desc.suffix, desc.minVal, desc.maxVal, val))
                    return false;
                tempVoice.sampleValues[i] = val;
            }
            seenSample = true;
        }
        else
        {
            return false;
        }
    }

    if (! parser.skipPrologAndComments() || ! parser.atEnd())
        return false;

    if (! seenSynth || ! seenGear || ! seenSculpt || ! tempVoice.isValid())
        return false;

    outVoice = std::move (tempVoice);
    outPresetName = std::move (tempName);
    return true;
}

} // namespace reza
