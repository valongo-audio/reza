#include "check.h"
#include "audit/KitAudit.h"
#include "audit/LibraryValidator.h"
#include "audit/LibraryManifest.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace reza;
using namespace reza::audit;

namespace
{

std::string readFile (const std::filesystem::path& p)
{
    std::ifstream f (p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::filesystem::path libraryPath (const char* name)
{
    return std::filesystem::path (REZA_SOURCE_DIR) / "library" / name;
}

std::string replaced (std::string s, const std::string& from, const std::string& to)
{
    const auto at = s.find (from);
    CHECK (at != std::string::npos);
    return at == std::string::npos ? s : s.replace (at, from.size(), to);
}

bool manifestOk (const std::string& text)
{
    LibraryManifest m;
    std::string error;
    return parseLibraryManifest (text, m, error);
}

} // namespace

TEST (library_manifest_matches_the_embedded_kits)
{
    LibraryManifest m;
    std::string error;
    CHECK (parseLibraryManifest (readFile (libraryPath ("manifest.xml")), m, error));
    CHECK (m.genres.size() == 10);

    // Program order and engine tag of the embedded kits (generated from this same manifest).
    CHECK (m.kits.size() == factory_kits::all().size());
    for (std::size_t i = 0; i < factory_kits::all().size() && i < m.kits.size(); ++i)
    {
        const auto& kit = factory_kits::all()[i];
        CHECK (m.kits[i].id == kit.id);
        CHECK (m.kits[i].id == slugify (kit.name));
        CHECK (m.kits[i].file == "kits/" + m.kits[i].genre + "/" + m.kits[i].id + ".rezakit");
        CHECK (m.kits[i].engine == computeKitEngine (kit.build()));
    }
}

TEST (library_xml_rejects_anything_unexpected)
{
    const auto manifest = readFile (libraryPath ("manifest.xml"));
    CHECK (manifestOk (manifest));
    CHECK (! manifestOk (replaced (manifest, "<REZA_LIBRARY version=\"1\">", "<REZA_LIBRARY version=\"2\">")));
    CHECK (! manifestOk (replaced (manifest, "bpm=\"118\"", "bpm=\"30\"")));
    CHECK (! manifestOk (replaced (manifest, "bpm=\"118\"", "bpm=\"118.5\"")));
    CHECK (! manifestOk (replaced (manifest, "bpm=\"118\"", "bpm=\"118\" swing=\"58\"")));
    CHECK (! manifestOk (replaced (manifest, "name=\"Signature &amp; Classics\"", "name=\"Signature &amp; Classics\" pattern=\"classics\"")));
    CHECK (! manifestOk (replaced (manifest, "bpm=\"118\"", "bpm=\"118\" colour=\"red\"")));
    CHECK (! manifestOk (replaced (manifest, "engine=\"club\"", "engine=\"727\"")));
    CHECK (! manifestOk (replaced (manifest, "genre=\"classics\" engine", "genre=\"polka\" engine")));
    CHECK (! manifestOk (replaced (manifest, "id=\"classic-club\"", "id=\"session-house\"")));
    CHECK (! manifestOk (replaced (manifest, "status=\"curated\"", "status=\"done\"")));
    CHECK (! manifestOk (manifest + "<EXTRA/>"));

    const auto with = [&] (const std::string& element) { return manifestOk (replaced (manifest, "</REZA_LIBRARY>", element + "</REZA_LIBRARY>")); };
    CHECK (with ("<WAIVE kit=\"tape-dub\" voice=\"3\" metric=\"rel\" reason=\"On purpose\"/>"));
    CHECK (with ("<WAIVE kit=\"tape-dub\" metric=\"kit\" reason=\"On purpose\"/>"));
    CHECK (! with ("<WAIVE kit=\"tape-dub\" metric=\"rel\" reason=\"No voice\"/>"));
    CHECK (! with ("<WAIVE kit=\"tape-dub\" voice=\"16\" metric=\"rel\" reason=\"x\"/>"));
    CHECK (! with ("<WAIVE kit=\"tape-dub\" voice=\"3\" metric=\"rel\" reason=\"\"/>"));
    CHECK (! with ("<WAIVE kit=\"nope\" voice=\"3\" metric=\"rel\" reason=\"x\"/>"));
    CHECK (with ("<VOICE id=\"deep-sub\" file=\"voices/kick/deep-sub.rezavoice\" type=\"kick\" engine=\"warm\" status=\"draft\" notes=\"\"/>"));
    CHECK (! with ("<VOICE id=\"deep-sub\" file=\"voices/kick/deep-sub.rezavoice\" type=\"gong\" engine=\"warm\" status=\"draft\" notes=\"\"/>"));
    CHECK (! with ("<KICK/>"));

    // Failed parses leave the output untouched.
    LibraryManifest keep;
    keep.genres.push_back ({ "a", "A" });
    std::string error;
    CHECK (! parseLibraryManifest ("<REZA_LIBRARY version=\"1\">", keep, error));
    CHECK (keep.genres.size() == 1 && ! error.empty());
}

