#pragma once

// Strict parser for library/manifest.xml. Pure C++17, no JUCE.
// Unknown tags or attributes, duplicates and out-of-range values reject the whole file, as with kit state.
// File existence and cross-checks against the kits belong to the library validator.

#include "RezaParams.h"
#include "RezaXml.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <initializer_list>
#include <string>
#include <vector>

namespace reza::audit
{

struct GenreEntry
{
    std::string id, name;
};

struct KitEntry
{
    std::string id, file, genre, engine, tags, status, notes;
    int bpm = 120; // suggested tempo, informational
};

struct VoicePresetEntry
{
    std::string id, file, type, engine, status, notes;
};

struct Waiver
{
    std::string kit, metric, reason;
    int voice = -1; // -1 = whole kit
};

struct LibraryManifest
{
    std::vector<GenreEntry> genres;
    std::vector<KitEntry> kits;
    std::vector<VoicePresetEntry> voices;
    std::vector<Waiver> waivers;

    const KitEntry* findKit (const std::string& id) const
    {
        const auto it = std::find_if (kits.begin(), kits.end(), [&] (const KitEntry& k) { return k.id == id; });
        return it == kits.end() ? nullptr : &*it;
    }

    const GenreEntry* findGenre (const std::string& id) const
    {
        const auto it = std::find_if (genres.begin(), genres.end(), [&] (const GenreEntry& g) { return g.id == id; });
        return it == genres.end() ? nullptr : &*it;
    }
};

/** File-name slug of a kit name: lower-case ASCII, "&" -> "and", other runs -> "-" ("Sub & Snap" -> "sub-and-snap"). */
inline std::string slugify (const std::string& name)
{
    std::string out;
    for (const char ch : name)
    {
        const auto c = static_cast<unsigned char> (ch);
        if (std::isalnum (c) != 0 && c < 128)
            out += static_cast<char> (std::tolower (c));
        else if (ch == '&')
            out += (out.empty() || out.back() == '-') ? "and" : "-and";
        else if (! out.empty() && out.back() != '-')
            out += '-';
    }
    while (! out.empty() && out.back() == '-')
        out.pop_back();
    return out;
}

namespace detail
{

inline bool isSlug (const std::string& s)
{
    return ! s.empty() && s.front() != '-' && s.back() != '-'
        && std::all_of (s.begin(), s.end(), [] (char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
}

inline bool oneOf (const std::string& s, std::initializer_list<const char*> options)
{
    return std::any_of (options.begin(), options.end(), [&] (const char* o) { return s == o; });
}

/** Every required attribute present and nothing beyond required + optional. */
inline bool hasExactly (const xml::XmlTag& tag, std::initializer_list<const char*> required, std::initializer_list<const char*> optional = {})
{
    for (const char* r : required)
        if (tag.attrs.find (r) == tag.attrs.end())
            return false;
    return std::all_of (tag.attrs.begin(), tag.attrs.end(), [&] (const auto& a)
    {
        return oneOf (a.first, required) || oneOf (a.first, optional);
    });
}

/** Consumes the matching close tag of a non-self-closing leaf element. */
inline bool closeLeaf (xml::MiniXmlParser& parser, const xml::XmlTag& tag)
{
    if (tag.isSelfClosing)
        return true;
    xml::XmlTag close;
    return parser.parseNextTag (close) && close.isClosing && close.name == tag.name;
}

inline bool openRoot (xml::MiniXmlParser& parser, const char* name)
{
    xml::XmlTag root;
    int version = 0;
    return parser.parseNextTag (root) && ! root.isClosing && ! root.isSelfClosing && root.name == name
        && hasExactly (root, { "version" }) && xml::requireIntAttr (root, "version", 1, 1, version);
}

inline bool isEngine (const std::string& s)
{
    return oneOf (s, { "club", "warm", "pcm", "snap", "reza" });
}

} // namespace detail

/** Parses <REZA_LIBRARY version="1">. On failure returns false, explains in `error` and leaves `out` untouched. */
inline bool parseLibraryManifest (const std::string& text, LibraryManifest& out, std::string& error)
{
    using namespace detail;
    LibraryManifest m;
    xml::MiniXmlParser parser (text);
    const auto fail = [&error] (const std::string& why) { error = why; return false; };

    if (! openRoot (parser, "REZA_LIBRARY"))
        return fail ("root must be <REZA_LIBRARY version=\"1\">");

    for (;;)
    {
        xml::XmlTag tag;
        if (! parser.parseNextTag (tag))
            return fail ("malformed XML");
        if (tag.isClosing)
        {
            if (tag.name != "REZA_LIBRARY")
                return fail ("unexpected </" + tag.name + ">");
            break;
        }
        if (! closeLeaf (parser, tag))
            return fail ("<" + tag.name + "> must be empty");
        auto& a = tag.attrs;

        if (tag.name == "GENRE")
        {
            if (! hasExactly (tag, { "id", "name" }) || ! isSlug (a["id"]) || a["name"].empty())
                return fail ("invalid <GENRE id=\"" + a["id"] + "\">");
            if (m.findGenre (a["id"]) != nullptr)
                return fail ("duplicate genre " + a["id"]);
            m.genres.push_back ({ a["id"], a["name"] });
        }
        else if (tag.name == "KIT")
        {
            KitEntry k;
            if (! hasExactly (tag, { "id", "file", "genre", "engine", "bpm", "tags", "status", "notes" })
                || ! isSlug (a["id"]) || a["file"].empty() || ! (isEngine (a["engine"]) || a["engine"] == "MIX")
                || ! oneOf (a["status"], { "draft", "curated" }) || ! xml::requireIntAttr (tag, "bpm", 60, 200, k.bpm))
                return fail ("invalid <KIT id=\"" + a["id"] + "\">");
            if (m.findGenre (a["genre"]) == nullptr)
                return fail ("kit " + a["id"] + ": unknown genre " + a["genre"]);
            if (m.findKit (a["id"]) != nullptr)
                return fail ("duplicate kit " + a["id"]);
            k.id = a["id"]; k.file = a["file"]; k.genre = a["genre"]; k.engine = a["engine"];
            k.tags = a["tags"]; k.status = a["status"]; k.notes = a["notes"];
            m.kits.push_back (std::move (k));
        }
        else if (tag.name == "VOICE")
        {
            if (! hasExactly (tag, { "id", "file", "type", "engine", "status", "notes" }) || ! isSlug (a["id"]) || a["file"].empty()
                || ! oneOf (a["type"], { "kick", "snare", "clap", "closed-hat", "open-hat", "tom", "rim", "crash", "conga", "cowbell", "ride", "shaker" })
                || ! isEngine (a["engine"]) || ! oneOf (a["status"], { "draft", "curated" }))
                return fail ("invalid <VOICE id=\"" + a["id"] + "\">");
            if (std::any_of (m.voices.begin(), m.voices.end(), [&] (const auto& v) { return v.id == a["id"]; }))
                return fail ("duplicate voice " + a["id"]);
            m.voices.push_back ({ a["id"], a["file"], a["type"], a["engine"], a["status"], a["notes"] });
        }
        else if (tag.name == "WAIVE")
        {
            Waiver w;
            if (! hasExactly (tag, { "kit", "metric", "reason" }, { "voice" }) || ! isSlug (a["kit"]) || a["reason"].empty()
                || ! oneOf (a["metric"], { "rel", "crest", "sub", "mid", "hi", "peak", "vel", "kit" })
                || (a.count ("voice") != 0 && ! xml::requireIntAttr (tag, "voice", 0, kNumVoices - 1, w.voice))
                || ((a["metric"] == "kit") != (w.voice < 0)))
                return fail ("invalid <WAIVE kit=\"" + a["kit"] + "\">");
            w.kit = a["kit"]; w.metric = a["metric"]; w.reason = a["reason"];
            m.waivers.push_back (std::move (w));
        }
        else
        {
            return fail ("unknown element <" + tag.name + ">");
        }
    }

    if (! parser.skipPrologAndComments() || ! parser.atEnd())
        return fail ("trailing content after </REZA_LIBRARY>");
    for (const auto& w : m.waivers)
        if (m.findKit (w.kit) == nullptr)
            return fail ("waiver for unknown kit " + w.kit);

    out = std::move (m);
    return true;
}

} // namespace reza::audit
