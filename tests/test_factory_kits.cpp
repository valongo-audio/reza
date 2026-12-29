#include "check.h"
#include "RezaFactoryKits.h"
#include "RezaState.h"
#include "audit/LibraryManifest.h"
#include "audit/LibraryValidator.h"
#include "factory_kit_hash.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

using namespace reza;

namespace
{

std::string readFile (const std::string& relative)
{
    std::ifstream f (std::string (REZA_SOURCE_DIR) + "/" + relative, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// Fingerprints of the pinned kits, by id (program positions are no longer fixed).
// If one changes unexpectedly, a factory kit sounds different: that needs an explicit decision, not a golden update.
struct Golden { const char* id; const char* name; std::uint64_t hash; };

constexpr Golden kPinnedKits[] = {
    // Re-pinned once for the public names and the PCM/SNAP index swap (model 2 <-> 3). The hash includes the name and the
    // `model` values; re-hashing with the old name and the old indices gives the previous values exactly, so no sound changed.
    // Only the Init kits are pinned: the Classic kits evolve (their neutral state lives on in the Init kits below).
    // The Init kits are bit-for-bit copies of the neutral Classic kits of that moment; only id and name changed (hashes include the name).
    { "init-club", "Init Club", 0x6cb1a73fe1418395ull },
    { "init-warm", "Init Warm", 0x31107733cf0a972eull },
    { "init-snap", "Init Snap", 0x7eac8d3bbe8f2f5bull },
    { "init-pcm", "Init PCM", 0x8748d273f5db6b0aull },
    };

// The same four Init kits fingerprinted under the name of the Classic kit they were copied from: the values equal the
// neutral Classic ones of that moment (0x82c03befa70f888f is the pinned classic-club above). Init must never change; Classic may. Init Snap was re-pinned once, on purpose (Kick/Open Hat balance).
struct InitCopy { const char* id; const char* legacyName; std::uint64_t hash; };

constexpr InitCopy kInitCopies[] = {
    { "init-club", "Classic Club", 0x1267ae9ba386367dull },
    { "init-warm", "Classic Warm", 0x7eb96f6df9d4b966ull },
    { "init-snap", "Classic Snap", 0x3580065ee9a96f93ull },
    { "init-pcm", "Classic PCM", 0x3f8558e322c042f2ull },
};

bool isSlug (const std::string& s)
{
    if (s.empty() || s.front() == '-' || s.back() == '-')
        return false;
    for (const char c : s)
        if (! ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
            return false;
    return true;
}

} // namespace

TEST (factory_kits_pinned_kits_keep_their_exact_state)
{
    for (const auto& g : kPinnedKits)
    {
        const auto* kit = factory_kits::byId (g.id);
        CHECK (kit != nullptr);
        if (kit == nullptr)
            continue;
        CHECK (std::string (kit->name) == g.name);
        CHECK (test::kitFingerprint (kit->build(), kit->name) == g.hash);
    }
}

TEST (factory_init_kits_keep_the_values_of_the_neutral_classic_kits)
{
    for (const auto& c : kInitCopies)
    {
        const auto* kit = factory_kits::byId (c.id);
        CHECK (kit != nullptr);
        if (kit != nullptr)
            CHECK (test::kitFingerprint (kit->build(), c.legacyName) == c.hash);
    }
}

TEST (factory_kits_api_matches_the_library_files)
{
    audit::LibraryManifest manifest;
    std::string error;
    CHECK (audit::parseLibraryManifest (readFile ("library/manifest.xml"), manifest, error));
    CHECK (factory_kits::all().size() == manifest.kits.size());

    std::set<std::string> names;
    for (std::size_t i = 0; i < manifest.kits.size() && i < factory_kits::all().size(); ++i)
    {
        const auto& kit = factory_kits::all()[i];
        const auto& entry = manifest.kits[i];
        CHECK (entry.id == kit.id);
        CHECK (entry.genre == kit.genreId);
        CHECK (manifest.findGenre (entry.genre) != nullptr && manifest.findGenre (entry.genre)->name == kit.genreName);
        CHECK (entry.engine == kit.engine);
        CHECK (entry.tags == kit.tags);
        CHECK (entry.status == kit.status);
        CHECK (entry.bpm == kit.bpm);

        KitSnapshot fromFile = KitSnapshot::makeDefault();
        std::string fileName;
        CHECK (deserializeStateXml (readFile ("library/" + entry.file), fromFile, fileName));
        CHECK (fileName == kit.name);
        CHECK (test::kitFingerprint (fromFile, fileName) == test::kitFingerprint (kit.build(), kit.name));
        CHECK (kit.build().isValid());
        CHECK (names.insert (kit.name).second);
    }
}

TEST (factory_kits_by_id_and_unknown_ids)
{
    const auto* k = factory_kits::byId ("reza-signature");
    CHECK (k != nullptr);
    CHECK (k == &factory_kits::all().front()); // startup kit 
    CHECK (std::string (k->name) == "Reza Signature");
    CHECK (factory_kits::byId ("classic-club") != nullptr);
    CHECK (factory_kits::byId ("") == nullptr);
    CHECK (factory_kits::byId ("classic-club ") == nullptr);
    CHECK (factory_kits::byId ("no-such-kit") == nullptr);
}

TEST (factory_program_follows_the_kit_name)
{
    // The kit arrows step from this program after a project load, undo or A/B.
    const auto& kits = factory_kits::all();
    for (std::size_t i = 0; i < kits.size(); ++i)
    {
        const std::string name = kits[i].name;
        CHECK (factory_kits::programForKitName (name, -1) == static_cast<int> (i));
        CHECK (factory_kits::programForKitName (name + " (Rnd)", -1) == static_cast<int> (i));
    }
    // A kit that is not from the factory leaves the arrows where they were.
    for (const char* other : { "", "Custom", "My kit", " (Rnd)", "My kit (Rnd)" })
        CHECK (factory_kits::programForKitName (other, 7) == 7);
}

// Reza Signature opens the list as a four-engine MIX kit, followed by the four modernised Classic kits (positions 1-4).
TEST (factory_signature_and_classic_kits_open_the_library)
{
    const auto& all = factory_kits::all();
    CHECK (all.size() >= 5);
    const char* const order[] = { "reza-signature", "classic-club", "classic-warm", "classic-pcm", "classic-snap" };
    for (std::size_t i = 0; i < 5 && i < all.size(); ++i)
    {
        CHECK (std::string (all[i].id) == order[i]);
        CHECK (std::string (all[i].genreId) == "classics");
        CHECK (std::string (all[i].status) == "curated");
    }
    if (all.size() < 5)
        return;

    // Signature: all four engines, at most 6 voices each (the validator calls it MIX), 126 BPM.
    const auto sig = all[0].build();
    std::array<int, kNumModels> perEngine {};
    for (int v = 0; v < kNumVoices; ++v)
        ++perEngine[static_cast<std::size_t> (static_cast<int> (sig.voiceModel (v)))];
    for (int m = 0; m < static_cast<int> (Model::MReza); ++m) // the four classic engines; SYN stays out of Signature
        CHECK (perEngine[static_cast<std::size_t> (m)] >= 1 && perEngine[static_cast<std::size_t> (m)] <= 6);
    CHECK (perEngine[static_cast<std::size_t> (Model::MReza)] == 0);
    CHECK (all[0].bpm == 126);

    // Each Classic keeps its single engine and is no longer the neutral Init: SCULPT, channel strip, room and master rack are set.
    const char* const classicOf[] = { "classic-club", "classic-warm", "classic-snap", "classic-pcm" };
    const char* const initOf[] = { "init-club", "init-warm", "init-snap", "init-pcm" };
    for (int i = 0; i < 4; ++i)
    {
        const auto snap = factory_kits::byId (classicOf[i])->build();
        const auto init = factory_kits::byId (initOf[i])->build();
        CHECK (std::string (factory_kits::byId (classicOf[i])->engine) == modelManifestTag (init.voiceModel (0)));
        CHECK (test::kitFingerprint (snap, "x") != test::kitFingerprint (init, "x"));
        CHECK (snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Glue))] > 0.0f);
        int withSculpt = 0;
        for (int v = 0; v < kNumVoices; ++v)
            withSculpt += snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::SculptExcite))] > 0.0f
                          || snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::SculptSnap))] > 0.0f
                          || snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::SculptColorAmount))] > 0.0f;
        CHECK (withSculpt >= 8);
    }
}

// Factory catalogue order: classic and genre kits, eight expansion families, then the five Init kits.
TEST (factory_library_has_eighteen_genres_and_init_kits_last)
{
    audit::LibraryManifest manifest;
    std::string error;
    CHECK (audit::parseLibraryManifest (readFile ("library/manifest.xml"), manifest, error));

    const char* const genres[] = { "classics", "techno", "house", "electro-breaks", "hiphop-trap", "synthwave-pop",
                                   "dub-downtempo", "industrial", "idm-experimental", "modern-club", "future-drums",
                                   "analog-boutique", "digital-vintage", "organic-tribal", "industrial-design",
                                   "cinematic", "experimental", "reza-engine", "init" };
    CHECK (manifest.genres.size() == std::size (genres));
    for (std::size_t i = 0; i < std::size (genres) && i < manifest.genres.size(); ++i)
        CHECK (manifest.genres[i].id == genres[i]);

    const auto& all = factory_kits::all();
    CHECK (all.size() == 92 && manifest.kits.size() == 92);
    if (all.size() < 5)
        return;
    CHECK (std::string (all.front().id) == "reza-signature");

    const char* const init[] = { "init-club", "init-warm", "init-pcm", "init-snap", "init-reza" };
    for (std::size_t i = 0; i < 5; ++i)
    {
        CHECK (std::string (all[all.size() - 5 + i].id) == init[i]);
        CHECK (std::string (all[all.size() - 5 + i].genreId) == "init");
    }
    for (std::size_t i = 0; i + 5 < all.size(); ++i)
        CHECK (std::string (all[i].genreId) != "init");

    std::set<std::string> usedGenres;
    for (const auto& kit : all)
    {
        usedGenres.insert (kit.genreId);
        CHECK (manifest.findGenre (kit.genreId) != nullptr);
        for (const auto& path : kit.build().samplePaths)
            CHECK (path.empty());
    }
    CHECK (usedGenres.size() == std::size (genres)); // no empty genre
}

TEST (factory_library_holds_the_catalogue_kits_with_their_engines)
{
    CHECK (factory_kits::all().size() == 92);
    const std::set<std::string> expansionGenres { "modern-club", "future-drums", "analog-boutique", "digital-vintage",
                                                  "organic-tribal", "industrial-design", "cinematic", "experimental" };
    std::map<std::string, int> expansionCounts;
    std::array<int, kNumModels> expansionModels {};
    for (const auto& kit : factory_kits::all())
    {
        const auto snapshot = kit.build();
        CHECK (std::string (kit.engine) == audit::computeKitEngine (snapshot));
        if (expansionGenres.count (kit.genreId) != 0)
        {
            ++expansionCounts[kit.genreId];
            bool hasReza = false;
            for (int v = 0; v < kNumVoices; ++v)
            {
                const auto model = snapshot.voiceModel (v);
                ++expansionModels[static_cast<std::size_t> (model)];
                hasReza = hasReza || model == Model::MReza;
            }
            CHECK (hasReza);
            continue;
        }
        if (std::string (kit.genreId) == "reza-engine")
        {
            // The Reza Engine showcase: every voice on the REZA engine, no other engine.
            CHECK (std::string (kit.engine) == "reza");
            for (int v = 0; v < kNumVoices; ++v)
                CHECK (snapshot.voiceModel (v) == Model::MReza);
            continue;
        }
        const std::string id (kit.id);
        CHECK (std::string (kit.engine) == ((id == "tidal-memory" || id == "violet-orbit" || id == "reza-signature" || id == "session-house" || id == "hypnotic-minimal" || id == "tech-house-punch" || id == "uk-garage-2-step" || id == "boom-bap-dusty" || id == "tape-dub" || id == "martian-signals" || id == "iron-foundry" || id == "sub-steel" || id == "thump-pcm" || id == "tin-and-thunder" || id == "patchwork-four") ? "MIX" : (id == "classic-warm" || id == "init-warm" || id == "deep-warmth" || id == "electro-machine" || id == "sub-authority" || id == "midnight-organic" || id == "electro-crack" || id == "long-sub" || id == "dry-rig") ? "warm" : (id == "classic-snap" || id == "init-snap" || id == "acid-wire" || id == "lo-fi-cassette" || id == "fold-and-glitch" || id == "acid-tin" || id == "pocket-minimal") ? "snap" : (id == "classic-pcm" || id == "init-pcm" || id == "breakbeat-crunch" || id == "italo-pulse" || id == "neon-pcm" || id == "warehouse-87") ? "pcm" : (id == "init-reza") ? "reza" : "club"));
    }
    for (const auto& genre : expansionGenres)
        CHECK (expansionCounts[genre] == (genre == "experimental" ? 9 : 4));
    for (const auto count : expansionModels)
        CHECK (count > 0);
}

// Init Warm, Snap and PCM, copies of the Classic ones (Init kits): every synthesis control neutral, no Humanize, room or
// pan, neutral master bus. Only `vol` (relative levels) and `master_vol`
// (loudness) are set.
static void checkInitKitIsNeutral (const char* id, Model model)
{
    const auto* kit = factory_kits::byId (id);
    CHECK (kit != nullptr);
    if (kit == nullptr)
        return;
    const auto snap = kit->build();
    for (int v = 0; v < kNumVoices; ++v)
    {
        const auto value = [&] (VoiceParam p) { return snap.values[static_cast<std::size_t> (voiceParamIndex (v, p))]; };
        CHECK (value (VoiceParam::Model) == static_cast<float> (static_cast<int> (model)));
        CHECK (value (VoiceParam::Tune) == 0.0f);
        CHECK (value (VoiceParam::Decay) == 50.0f);
        CHECK (value (VoiceParam::Tone) == 50.0f);
        CHECK (value (VoiceParam::Punch) == 50.0f);
        CHECK (value (VoiceParam::Drive) == 0.0f);
        CHECK (value (VoiceParam::Filter) == 0.0f);
        CHECK (value (VoiceParam::Pan) == 0.0f);
        CHECK (value (VoiceParam::Humanize) == 0.0f);
        CHECK (value (VoiceParam::RoomSend) == 0.0f);
    }
}

TEST (factory_init_808_is_neutral_apart_from_levels)
{
    checkInitKitIsNeutral ("init-warm", Model::MWarm);
}

TEST (factory_init_606_is_neutral_apart_from_levels)
{
    checkInitKitIsNeutral ("init-snap", Model::MSnap);
}

TEST (factory_init_707_is_neutral_apart_from_levels)
{
    checkInitKitIsNeutral ("init-pcm", Model::MPcm);
}

TEST (factory_init_syn_is_a_copy_of_init_909_with_every_voice_on_syn)
{
    // A copy of Init 909 with the 16 voices on SYN; curated with the rest of the library (owner verdict, 2026-12-23).
    const auto* syn = factory_kits::byId ("init-reza");
    const auto* ref = factory_kits::byId ("init-club");
    CHECK (syn != nullptr && ref != nullptr);
    if (syn == nullptr || ref == nullptr)
        return;
    CHECK (std::string (syn->status) == "curated" && std::string (syn->engine) == "reza" && std::string (syn->genreId) == "init");
    const auto a = syn->build();
    const auto b = ref->build();
    for (int v = 0; v < kNumVoices; ++v)
    {
        for (int p = 0; p < kParamsPerVoice; ++p)
        {
            const auto idx = static_cast<std::size_t> (v * kParamsPerVoice + p);
            if (p == static_cast<int> (VoiceParam::Model))
                CHECK (a.values[idx] == static_cast<float> (static_cast<int> (Model::MReza)));
            else
                CHECK (a.values[idx] == b.values[idx]);
        }
        // The five SYN knobs sit at their defaults, which suit all 16 families.
        const auto knob = [&] (VoiceParam p) { return a.values[static_cast<std::size_t> (voiceParamIndex (v, p))]; };
        CHECK (knob (VoiceParam::SynWave) == 0.0f && knob (VoiceParam::SynMod) == 0.0f && knob (VoiceParam::SynNoiseFilter) == 1.0f);
        CHECK (knob (VoiceParam::SynNoiseReso) == 0.0f && knob (VoiceParam::SynNoiseGate) == 0.0f);
    }
}

TEST (factory_voices_api_matches_the_library_files)
{
    audit::LibraryManifest manifest;
    std::string error;
    CHECK (audit::parseLibraryManifest (readFile ("library/manifest.xml"), manifest, error));
    CHECK (factory_voices::all().size() == manifest.voices.size());
    CHECK (factory_voices::all().size() == 132); // existing 52, plus 16 per engine
    std::map<std::string, int> engineCounts;
    for (const auto& entry : manifest.voices)
        ++engineCounts[entry.engine];
    CHECK (engineCounts["club"] == 29);
    CHECK (engineCounts["warm"] == 27);
    CHECK (engineCounts["snap"] == 26);
    CHECK (engineCounts["pcm"] == 26);
    CHECK (engineCounts["reza"] == 24);

    std::set<std::string> names;
    for (std::size_t i = 0; i < manifest.voices.size() && i < factory_voices::all().size(); ++i)
    {
        const auto& voice = factory_voices::all()[i];
        const auto& entry = manifest.voices[i];
        CHECK (entry.id == voice.id);
        CHECK (entry.type == voice.type);
        CHECK (entry.engine == voice.engine);
        CHECK (entry.status == voice.status);

        VoiceSnapshot fromFile = VoiceSnapshot::makeDefault();
        std::string fileName;
        CHECK (deserializeVoiceXml (readFile ("library/" + entry.file), fromFile, fileName));
        CHECK (fileName == voice.name);
        // Same bytes once serialized: the embedded tables are exactly the file.
        CHECK (serializeVoiceXml (fromFile, fileName) == serializeVoiceXml (voice.build(), voice.name));
        CHECK (voice.build().isValid());
        const int sourceSlot = factory_voices::slotForType (voice.type);
        CHECK (sourceSlot >= 0 && sourceSlot < kNumVoices);
        CHECK (std::string (factory_voices::typeForSlot (sourceSlot)) == voice.type);
        const auto installedXml = serializeVoiceXml (voice.build(), voice.name, sourceSlot);
        CHECK (installedXml.find ("sourceVoice=\"" + std::to_string (sourceSlot) + "\"") != std::string::npos);
        CHECK (names.insert (voice.name).second);
        CHECK (factory_voices::byId (voice.id) == &voice);
    }
    CHECK (factory_voices::byId ("no-such-voice") == nullptr);
}

TEST (factory_library_strict_load_of_every_embedded_kit)
{
    std::set<std::string> ids, names;
    for (const auto& kit : factory_kits::all())
    {
        // The embedded table must survive the strict XML parser exactly as a .rezakit would.
        const auto xml = serializeStateXml (kit.build(), kit.name);
        KitSnapshot loaded = KitSnapshot::makeDefault();
        std::string loadedName;
        CHECK (deserializeStateXml (xml, loaded, loadedName));
        CHECK (loadedName == kit.name);
        CHECK (test::kitFingerprint (loaded, loadedName) == test::kitFingerprint (kit.build(), kit.name));

        CHECK (isSlug (kit.id));
        CHECK (ids.insert (kit.id).second);
        CHECK (names.insert (kit.name).second);
        CHECK (std::string (kit.status) == "draft" || std::string (kit.status) == "curated");
        CHECK (std::string (kit.engine) == audit::computeKitEngine (kit.build()));

        for (const auto& path : kit.build().samplePaths)
            CHECK (path.empty()); // library kits are pure DSP until RM.-1b
    }
}

TEST (factory_library_strict_load_of_every_embedded_voice)
{
    static const std::set<std::string> kTypes { "kick", "snare", "clap", "closed-hat", "open-hat", "tom", "rim",
                                                "crash", "conga", "cowbell", "ride", "shaker" };
    std::set<std::string> ids, names;
    for (const auto& voice : factory_voices::all())
    {
        const auto xml = serializeVoiceXml (voice.build(), voice.name);
        VoiceSnapshot loaded = VoiceSnapshot::makeDefault();
        std::string loadedName;
        CHECK (deserializeVoiceXml (xml, loaded, loadedName));
        CHECK (loadedName == voice.name);
        CHECK (serializeVoiceXml (loaded, loadedName) == xml);

        CHECK (isSlug (voice.id));
        CHECK (ids.insert (voice.id).second);
        CHECK (names.insert (voice.name).second);
        CHECK (kTypes.count (voice.type) == 1);
        CHECK (std::string (voice.engine) == modelManifestTag (voice.build().model()));
        CHECK (std::string (voice.status) == "draft" || std::string (voice.status) == "curated");
        CHECK (voice.build().samplePath.empty());
    }
}

TEST (factory_library_folder_validates_without_errors_or_warnings)
{
    // The only accepted warnings are deliberate MIDI note / choke changes that the manifest notes explain
    // (Rumble Bunker, Acid Wire and Martian Signals).
    const auto report = audit::validateLibrary (std::filesystem::path (REZA_SOURCE_DIR) / "library");
    CHECK (report.errors.empty());
    const std::string explained = "differs from the default (see notes)";
    for (const auto& w : report.warnings)
        CHECK (w.size() >= explained.size() && w.compare (w.size() - explained.size(), explained.size(), explained) == 0);
}
