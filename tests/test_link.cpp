#include "check.h"
#include "LinkBus.h"
#if __has_include("../../casal-trado/tools/pazo_link.h")
#define REZA_HAS_PAZOLINK_HEADER 1
#include "../../casal-trado/tools/pazo_link.h"
#else
#define REZA_HAS_PAZOLINK_HEADER 0
#endif

#include "RezaFactoryKits.h"
#include "RezaLink.h"
#include "RezaParams.h"
#include "RezaSessionTools.h"
#include "RezaState.h"
#include "RezaXml.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#if defined(_WIN32)
#include <process.h> // _getpid
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

// Compile-time LinkBus layout parity checks.
static_assert (linkbus::kLayoutVersion == 1, "LinkBus layout version must match casal-trado v1");
static_assert (linkbus::kMagic == 0x42574c50u, "LinkBus magic must match PLWB");
static_assert (static_cast<std::uint8_t> (linkbus::Kind::reza) == 3u, "Kind::reza must equal 3");
static_assert (sizeof (linkbus::Presence) == 944, "Presence size must equal 944 bytes");
static_assert (offsetof (linkbus::Presence, editRev) == 40, "Presence::editRev offset must be 40");
static_assert (offsetof (linkbus::Presence, track) == 48, "Presence::track offset must be 48");
static_assert (sizeof (linkbus::Header) == 4096, "Header size must equal 4096 bytes");
static_assert (offsetof (linkbus::Header, pullGeneration) == 192, "Header::pullGeneration offset must be 192");
static_assert (offsetof (linkbus::Header, pushGeneration) == 256, "Header::pushGeneration offset must be 256");
static_assert (sizeof (linkbus::Slot) == 1024, "Slot size must equal 1024 bytes");
static_assert (sizeof (linkbus::Segment) == 69632, "Segment size must equal 69632 bytes");

namespace
{
using namespace reza;
using namespace reza::live;

// Keeps the names of temporary folders and shared segments apart between test runs.
int testProcessId() noexcept
{
#if defined(_WIN32)
    return _getpid();
#else
    return static_cast<int> (getpid());
#endif
}

struct ScopedTestSegment
{
    char name[linkbus::kMaxSegmentName + 1] {};

    ScopedTestSegment()
    {
        static std::atomic<std::uint32_t> counter { 0u };
        char prefix[24] {};
        std::snprintf (prefix, sizeof (prefix), "/pwrlt.%d.", testProcessId());
        linkbus::segmentName (name, prefix, counter.fetch_add (1u, std::memory_order_relaxed) + 1u);
        linkbus::unlinkSegment (name);
    }

    ~ScopedTestSegment()
    {
        linkbus::unlinkSegment (name);
    }
};

struct ScopedTempDir
{
    std::filesystem::path root;
    std::filesystem::path liveDir;

    ScopedTempDir()
    {
        static std::atomic<std::uint64_t> seq { 0u };
        const std::uint64_t n = seq.fetch_add (1u, std::memory_order_relaxed) + 1u;
        root = std::filesystem::temp_directory_path()
               / ("reza_link_test_" + std::to_string (testProcessId()) + "_" + std::to_string (n));
        std::error_code ec;
        std::filesystem::remove_all (root, ec);
        std::filesystem::create_directories (root, ec);
        // Intentionally do NOT create liveDir upfront so tests can verify on-demand creation.
        liveDir = root / "live";
    }

    ~ScopedTempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all (root, ec);
    }
};

struct MockHost
{
    ParamBank bank;
    GlobalUndoHistory undo;
    CcSettings cc;
    std::string kitName { "Reza Signature" };
    std::atomic<bool> playing { false };

    MockHost()
    {
        const auto defSnap = factory_kits::all().front().build();
        bank.applySnapshot (defSnap);
    }

    TrackedState capture() const
    {
        TrackedState s;
        s.snapshot = bank.captureSnapshot();
        s.kitName = kitName;
        s.cc = cc;
        return s;
    }

    bool applyPazo (const KitSnapshot& snap, const std::string& name)
    {
        if (! snap.isValid())
            return false;
        undo.beginTransaction (bank.captureSnapshot(), kitName, "Pazo");
        bank.applySnapshot (snap);
        kitName = name.empty() ? "Custom" : name;
        undo.commitTransaction (bank.captureSnapshot(), kitName);
        return true;
    }

    bool undoOnce()
    {
        KitSnapshot prev;
        std::string prevName;
        if (! undo.undo (bank.captureSnapshot(), kitName, prev, prevName))
            return false;
        bank.applySnapshot (prev);
        kitName = prevName;
        return true;
    }

    bool redoOnce()
    {
        KitSnapshot next;
        std::string nextName;
        if (! undo.redo (bank.captureSnapshot(), kitName, next, nextName))
            return false;
        bank.applySnapshot (next);
        kitName = nextName;
        return true;
    }

    LiveBridge::HostAdapter adapter()
    {
        LiveBridge::HostAdapter a;
        a.captureState = [this] { return capture(); };
        a.applyPazoPatch = [this] (const KitSnapshot& snap, const std::string& name) { return applyPazo (snap, name); };
        a.isPlaying = [this] { return playing.load (std::memory_order_relaxed); };
        return a;
    }
};

std::string wrapPatch (std::string_view id, std::string_view kind, std::string_view editRev, const std::string& innerXml)
{
    std::ostringstream oss;
    oss << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<PAZO_PATCH";
    if (! id.empty())
        oss << " id=\"" << xml::escapeXmlAttr (std::string (id)) << '"';
    if (! kind.empty())
        oss << " kind=\"" << xml::escapeXmlAttr (std::string (kind)) << '"';
    if (! editRev.empty())
        oss << " edit_rev=\"" << xml::escapeXmlAttr (std::string (editRev)) << '"';
    oss << ">\n" << innerXml << "</PAZO_PATCH>\n";
    return oss.str();
}

std::string readTextFile (const std::filesystem::path& p)
{
    std::string out;
    (void) readFileToString (p, out);
    return out;
}

#if ! defined(_WIN32)
std::string shellEscapeSingleQuotes (const std::string& s)
{
    std::string out = "'";
    for (char c : s)
    {
        if (c == '\'')
            out += "'\\''";
        else
            out.push_back (c);
    }
    out.push_back ('\'');
    return out;
}

bool runCommandCapture (const std::string& cmd, std::string& outStdout, int& outExitCode)
{
    std::FILE* pipe = popen (cmd.c_str(), "r");
    if (pipe == nullptr)
        return false;
    outStdout.clear();
    char buf[4096];
    while (const std::size_t n = std::fread (buf, 1, sizeof (buf), pipe))
        outStdout.append (buf, n);
    const int status = pclose (pipe);
    if (WIFEXITED (status))
        outExitCode = WEXITSTATUS (status);
    else
        outExitCode = -1;
    return true;
}
#endif

bool readSlotPresence (const linkbus::Bus& bus, int slot, linkbus::Presence& out)
{
    std::uint32_t seen = linkbus::kNeverSeen;
    return bus.read (slot, seen, out) == linkbus::ReadResult::changed;
}
} // namespace

TEST (link_bus_header_byte_parity_with_casal_trado)
{
    const std::filesystem::path localPath = std::filesystem::path (REZA_SOURCE_DIR) / "Source" / "LinkBus.h";
    const std::filesystem::path siblingPath = std::filesystem::path (REZA_SOURCE_DIR).parent_path() / "casal-trado" / "common" / "LinkBus.h";

    std::string localText;
    CHECK (readFileToString (localPath, localText));
    CHECK (! localText.empty());

    std::error_code ec;
    if (std::filesystem::is_regular_file (siblingPath, ec))
    {
        std::string siblingText;
        CHECK (readFileToString (siblingPath, siblingText));
        CHECK (localText == siblingText);
    }
}

TEST (link_id_generation_and_live_dir_resolution)
{
    const std::string id1 = makeInstanceId();
    const std::string id2 = makeInstanceId();
    CHECK (isSafeId (id1));
    CHECK (isSafeId (id2));
    CHECK (id1 != id2);
    CHECK (id1.size() <= linkbus::kIdBytes);

    CHECK (! isSafeId (""));
    CHECK (! isSafeId ("."));
    CHECK (! isSafeId (".."));
    CHECK (! isSafeId ("bad/id"));
    CHECK (! isSafeId ("bad id"));
    CHECK (! isSafeId (std::string (linkbus::kIdBytes + 1, 'a')));
    CHECK (isSafeId (std::string (linkbus::kIdBytes, 'a')));

    // State XML never persists the ephemeral link id.
    const std::string xml = serializeStateXml (KitSnapshot::makeDefault(), "Reza Signature");
    CHECK (xml.find (id1) == std::string::npos);

    // Fallback live directory when PAZO_LIVE_DIR is not set in environment.
    const char* prevEnv = std::getenv ("PAZO_LIVE_DIR");
    if (prevEnv == nullptr || prevEnv[0] == '\0')
    {
        const auto fallback = std::filesystem::path ("/tmp/custom-app-support/Valongo Audio/live");
        CHECK (resolveLiveDirectory (fallback) == fallback);
    }
}

TEST (link_presence_registration_heartbeat_updates_and_clean_vacate)
{
    ScopedTestSegment seg;
    ScopedTempDir tmp;
    MockHost host;

    int64_t t = 100000;
    LiveBridge bridge;
    bridge.start (host.adapter(), seg.name, tmp.liveDir, t);

    CHECK (bridge.isStarted());
    CHECK (bridge.isBusReady());
    CHECK (bridge.slot() >= 0);
    CHECK (bridge.editRev() == 0u);
    CHECK (isSafeId (bridge.id()));

    linkbus::Bus observer;
    CHECK (observer.open (seg.name, t) == linkbus::OpenState::ready);
    CHECK (observer.ownerOf (bridge.slot()) != 0u);

    linkbus::Presence p {};
    CHECK (readSlotPresence (observer, bridge.slot(), p));
    CHECK (p.idView() == bridge.id());
    CHECK (p.kind == linkbus::Kind::reza);
    CHECK (p.playAs == 0);
    CHECK (p.activePart == 0);
    CHECK (p.songMode == 0);
    CHECK (p.playing == 0);
    CHECK (p.editRev == 0u);
    CHECK (p.trackView().empty());
    CHECK (p.songPathView().empty());
    CHECK (p.songFactoryView().empty());
    CHECK (p.songNameView() == "Reza Signature");

    // Track update publishes immediately.
    bridge.setTrack ("Drums 909", t + 10);
    CHECK (readSlotPresence (observer, bridge.slot(), p));
    CHECK (p.trackView() == "Drums 909");

    // Playing state from atomic flag updates on tick.
    host.playing.store (true, std::memory_order_relaxed);
    bridge.tick (t + 33);
    CHECK (readSlotPresence (observer, bridge.slot(), p));
    CHECK (p.playing == 1);

    // Every state mutation bumps monotonic editRev and updates Presence:
    // 1) Parameter edit
    host.bank.setVoice (0, VoiceParam::Tune, -2.5f);
    bridge.notifyStateChanged (t + 50);
    CHECK (bridge.editRev() == 1u);
    CHECK (readSlotPresence (observer, bridge.slot(), p));
    CHECK (p.editRev == 1u);

    // 2) Sample path change
    host.bank.setSamplePath (0, "/Samples/Kick_Sub_C1.wav");
    bridge.tick (t + 80);
    CHECK (bridge.editRev() == 2u);

    // 3) CC-map & ccVoice changes
    host.cc.ccVoice = 3;
    bridge.notifyStateChanged (t + 90);
    CHECK (bridge.editRev() == 3u);
    host.cc.entries.push_back ({ 74, dsp::CcKind::Voice, static_cast<int> (VoiceParam::Filter) });
    bridge.notifyStateChanged (t + 100);
    CHECK (bridge.editRev() == 4u);

    // 4) Kit name change + UTF-8 safe truncation at 128 bytes
    const std::string longKit = std::string (linkbus::kSongNameBytes - 1, 'k') + "\xc3\xa9" + "_tail";
    host.kitName = longKit;
    bridge.notifyStateChanged (t + 110);
    CHECK (bridge.editRev() == 5u);
    CHECK (readSlotPresence (observer, bridge.slot(), p));
    CHECK (p.editRev == 5u);
    CHECK (p.songNameView() == std::string (linkbus::kSongNameBytes - 1, 'k'));

    // Heartbeat refreshes timestamp every kHeartbeatMs without tearing or extra publishes when unchanged.
    const std::uint64_t pubsBefore = bridge.presencePublishCount();
    const std::uint64_t hbBefore = observer.heartbeatOf (bridge.slot());
    bridge.tick (t + linkbus::kHeartbeatMs + 200);
    CHECK (observer.heartbeatOf (bridge.slot()) == static_cast<std::uint64_t> (t + linkbus::kHeartbeatMs + 200));
    CHECK (observer.heartbeatOf (bridge.slot()) > hbBefore);
    CHECK (bridge.presencePublishCount() == pubsBefore);

    // Reap frees dead slots from crashed peers.
    linkbus::Presence deadP {};
    linkbus::makePresence (deadP, "crashed-peer", linkbus::Kind::casal, 0, "Bass", "", "", "Dead");
    const int deadSlot = observer.claim (0xCAFEBABEu, t - linkbus::kDeadMs, deadP);
    CHECK (deadSlot >= 0);
    bridge.tick (t + 2 * linkbus::kHeartbeatMs + 200);
    CHECK (observer.ownerOf (deadSlot) == 0u);

    // Destruction / stop vacates slot cleanly and leaves the shared memory segment mapped for observer (no shm_unlink).
    const int claimedSlot = bridge.slot();
    bridge.stop();
    CHECK (observer.ownerOf (claimedSlot) == 0u);
    CHECK (observer.generation (linkbus::Generation::pull) == 0u);
}

TEST (link_pull_snapshot_format_atomic_write_and_zero_io_when_unchanged)
{
    ScopedTestSegment seg;
    ScopedTempDir tmp;
    MockHost host;

    host.kitName = "Acid & \"909\" <Live>";
    host.bank.setVoice (0, VoiceParam::Tune, 3.25f);
    host.bank.setMidiNote (1, 40);
    host.cc.ccVoice = 2;
    host.cc.entries.push_back ({ 1, dsp::CcKind::Voice, static_cast<int> (VoiceParam::Decay) });

    int64_t t = 200000;
    LiveBridge bridge;
    bridge.start (host.adapter(), seg.name, tmp.liveDir, t);
    bridge.setTrack ("Kit <Main> & \"1\"", t + 5);
    host.playing.store (true, std::memory_order_relaxed);

    // Run 200 ticks (over multiple heartbeat intervals) with unchanged generations: ZERO disk I/O!
    for (int i = 1; i <= 200; ++i)
        bridge.tick (t + i * 33);

    std::error_code ec;
    CHECK (bridge.diskIoCount() == 0u);
    CHECK (bridge.pullHandledCount() == 0u);
    CHECK (bridge.pushHandledCount() == 0u);
    CHECK (! std::filesystem::exists (tmp.liveDir, ec));

    // Trigger pullGeneration from Pazo side.
    linkbus::Bus pazo;
    CHECK (pazo.open (seg.name, t) == linkbus::OpenState::ready);
    CHECK (pazo.bump (linkbus::Generation::pull));
    const std::uint64_t gen = pazo.generation (linkbus::Generation::pull);

    // Also make a state edit right before tick to verify pull catches latest editRev & XML together.
    host.bank.setMaster (MasterParam::Drive, 42.0f);
    bridge.tick (t + 7000);

    CHECK (bridge.pullHandledCount() == 1u);
    CHECK (bridge.diskIoCount() == 1u);

    const std::filesystem::path snapPath = tmp.liveDir / (bridge.id() + ".xml");
    const std::filesystem::path tmpPath = tmp.liveDir / (bridge.id() + ".xml.tmp");
    CHECK (std::filesystem::is_regular_file (snapPath, ec));
    CHECK (! std::filesystem::exists (tmpPath, ec));

    const std::string xmlText = readTextFile (snapPath);
    CHECK (xmlText.find ("<?xml version=\"1.0\" encoding=\"UTF-8\"?>") == 0);

    xml::MiniXmlParser parser (xmlText);
    xml::XmlTag root;
    CHECK (parser.parseNextTag (root));
    CHECK (root.name == "PAZO_LIVE");
    CHECK (root.attrs["gen"] == std::to_string (gen));
    CHECK (root.attrs["id"] == bridge.id());
    CHECK (root.attrs["kind"] == "reza");
    CHECK (root.attrs["edit_rev"] == std::to_string (bridge.editRev()));
    CHECK (root.attrs["track"] == "Kit <Main> & \"1\"");
    CHECK (root.attrs["song_name"] == "Acid & \"909\" <Live>");
    CHECK (root.attrs["playing"] == "true");

    // Extract inner <REZA> and verify strict state round-trip.
    const std::size_t rezaPos = xmlText.find ("<REZA ");
    const std::size_t closePos = xmlText.rfind ("</PAZO_LIVE>");
    CHECK (rezaPos != std::string::npos && closePos != std::string::npos && closePos > rezaPos);
    const std::string innerReza = xmlText.substr (rezaPos, closePos - rezaPos);
    KitSnapshot parsedSnap;
    std::string parsedName;
    CcSettings parsedCc;
    CHECK (deserializeStateXml (innerReza, parsedSnap, parsedName, &parsedCc));
    CHECK (parsedName == host.kitName);
    CHECK (std::fabs (parsedSnap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Drive))] - 42.0f) < 1e-3f);
    CHECK (std::fabs (parsedSnap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Tune))] - 3.25f) < 1e-3f);
    CHECK (parsedSnap.midiNotes[1] == 40);
    CHECK (parsedCc.ccVoice == 2);
    CHECK (parsedCc.entries.size() == 1u && parsedCc.entries[0].cc == 1);

    // Subsequent ticks without generation change perform zero additional disk I/O.
    const std::uint64_t ioAfterPull = bridge.diskIoCount();
    for (int i = 0; i < 50; ++i)
        bridge.tick (t + 7100 + i * 33);
    CHECK (bridge.diskIoCount() == ioAfterPull);

    // Push generation bump without a patch file for this id does zero disk writes.
    CHECK (pazo.bump (linkbus::Generation::push));
    bridge.tick (t + 9000);
    CHECK (bridge.diskIoCount() == ioAfterPull);
    CHECK (bridge.pushHandledCount() == 0u);
    CHECK (! std::filesystem::exists (tmp.liveDir / (bridge.id() + ".ack.json"), ec));
}

TEST (link_push_happy_path_updates_kit_bumps_rev_and_undoes_in_one_step)
{
    ScopedTestSegment seg;
    ScopedTempDir tmp;
    MockHost host;

    int64_t t = 300000;
    LiveBridge bridge;
    bridge.start (host.adapter(), seg.name, tmp.liveDir, t);

    linkbus::Bus pazo;
    CHECK (pazo.open (seg.name, t) == linkbus::OpenState::ready);

    const KitSnapshot beforeSnap = host.bank.captureSnapshot();
    const std::string beforeName = host.kitName;

    auto newSnap = factory_kits::byId ("classic-club")->build();
    newSnap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Tune))] = -4.5f;
    newSnap.values[static_cast<std::size_t> (voiceParamIndex (1, VoiceParam::Decay))] = 75.0f;
    newSnap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Drive))] = 55.0f;
    newSnap.midiChannel = 10;
    newSnap.midiNotes[0] = 35;
    newSnap.chokeGroups[5] = 3;
    newSnap.outputBuses[2] = 4;
    const std::string newKitName = "Pazo Techno 909";
    const std::string innerXml = serializeStateXml (newSnap, newKitName);
    const std::string patchXml = wrapPatch (bridge.id(), "reza", "0", innerXml);

    const std::filesystem::path patchPath = tmp.liveDir / (bridge.id() + ".patch.xml");
    const std::filesystem::path ackPath = tmp.liveDir / (bridge.id() + ".ack.json");
    const std::filesystem::path ackTmpPath = tmp.liveDir / (bridge.id() + ".ack.json.tmp");
    CHECK (writeFileAtomically (patchPath, patchXml));

    CHECK (pazo.bump (linkbus::Generation::push));
    const std::uint64_t pushGen = pazo.generation (linkbus::Generation::push);
    bridge.tick (t + 33);

    std::error_code ec;
    CHECK (! std::filesystem::exists (patchPath, ec));
    CHECK (std::filesystem::is_regular_file (ackPath, ec));
    CHECK (! std::filesystem::exists (ackTmpPath, ec));

    const std::string ackText = readTextFile (ackPath);
    CHECK (ackText == "{\"gen\":" + std::to_string (pushGen)
                      + ",\"id\":\"" + bridge.id()
                      + "\",\"status\":\"applied\",\"new_edit_rev\":1}\n");

    // Verify kit applied and bus presence updated immediately.
    CHECK (bridge.editRev() == 1u);
    CHECK (host.kitName == newKitName);
    CHECK (std::fabs (host.bank.getVoice (0, VoiceParam::Tune) - (-4.5f)) < 1e-4f);
    CHECK (std::fabs (host.bank.getVoice (1, VoiceParam::Decay) - 75.0f) < 1e-4f);
    CHECK (std::fabs (host.bank.getMaster (MasterParam::Drive) - 55.0f) < 1e-4f);
    CHECK (host.bank.getMidiChannel() == 10);
    CHECK (host.bank.getMidiNote (0) == 35);
    CHECK (host.bank.getChokeGroup (5) == 3);
    CHECK (host.bank.getOutputBus (2) == 4);

    linkbus::Presence p {};
    CHECK (readSlotPresence (pazo, bridge.slot(), p));
    CHECK (p.editRev == 1u);
    CHECK (p.songNameView() == newKitName);

    // Undo reverts the ENTIRE Pazo push in ONE step and bumps editRev!
    CHECK (host.undo.undoCount() == 1u);
    CHECK (host.undo.nextUndoLabel() == "Pazo");
    CHECK (host.undoOnce());
    bridge.notifyStateChanged (t + 66);
    CHECK (! host.undo.canUndo());
    CHECK (host.kitName == beforeName);
    CHECK (GlobalUndoHistory::snapshotsEqual (host.bank.captureSnapshot(), beforeSnap));
    CHECK (bridge.editRev() == 2u);
    CHECK (readSlotPresence (pazo, bridge.slot(), p));
    CHECK (p.editRev == 2u);
    CHECK (p.songNameView() == beforeName);

    // Redo re-applies in ONE step and bumps editRev again.
    CHECK (host.redoOnce());
    bridge.notifyStateChanged (t + 99);
    CHECK (host.kitName == newKitName);
    CHECK (bridge.editRev() == 3u);
}

TEST (link_push_conflict_leaves_kit_untouched_and_writes_conflict_ack)
{
    ScopedTestSegment seg;
    ScopedTempDir tmp;
    MockHost host;

    int64_t t = 400000;
    LiveBridge bridge;
    bridge.start (host.adapter(), seg.name, tmp.liveDir, t);

    linkbus::Bus pazo;
    CHECK (pazo.open (seg.name, t) == linkbus::OpenState::ready);

    // Simulate user editing a parameter AFTER pull (even before notifyStateChanged was called!).
    host.bank.setVoice (2, VoiceParam::Decay, 63.0f);
    host.kitName = "User Modified Kit";
    const KitSnapshot expectedUntouched = host.bank.captureSnapshot();

    auto incomingSnap = factory_kits::byId ("detroit-techno")->build();
    const std::string patchXml = wrapPatch (bridge.id(), "reza", "0", serializeStateXml (incomingSnap, "Stale Patch"));
    const std::filesystem::path patchPath = tmp.liveDir / (bridge.id() + ".patch.xml");
    const std::filesystem::path ackPath = tmp.liveDir / (bridge.id() + ".ack.json");
    CHECK (writeFileAtomically (patchPath, patchXml));

    CHECK (pazo.bump (linkbus::Generation::push));
    const std::uint64_t pushGen = pazo.generation (linkbus::Generation::push);
    bridge.tick (t + 33);

    std::error_code ec;
    CHECK (! std::filesystem::exists (patchPath, ec));
    CHECK (std::filesystem::is_regular_file (ackPath, ec));

    // EditRev bumped 0 -> 1 from user edit; stale edit_rev="0" rejected with conflict.
    CHECK (bridge.editRev() == 1u);
    CHECK (host.kitName == "User Modified Kit");
    CHECK (GlobalUndoHistory::snapshotsEqual (host.bank.captureSnapshot(), expectedUntouched));
    CHECK (! host.undo.canUndo());

    const std::string ackText = readTextFile (ackPath);
    CHECK (ackText == "{\"gen\":" + std::to_string (pushGen)
                      + ",\"id\":\"" + bridge.id()
                      + "\",\"status\":\"conflict\",\"current_edit_rev\":1}\n");
}

TEST (link_push_invalid_xml_and_bad_wrappers_leave_kit_untouched_and_write_error_ack)
{
    ScopedTestSegment seg;
    ScopedTempDir tmp;
    MockHost host;

    int64_t t = 500000;
    LiveBridge bridge;
    bridge.start (host.adapter(), seg.name, tmp.liveDir, t);

    linkbus::Bus pazo;
    CHECK (pazo.open (seg.name, t) == linkbus::OpenState::ready);

    const KitSnapshot originalSnap = host.bank.captureSnapshot();
    const std::string originalName = host.kitName;
    const std::string validInner = serializeStateXml (factory_kits::byId ("classic-club")->build(), "Valid");

    std::string wrongVersionXml = validInner;
    const auto vpos = wrongVersionXml.find ("version=\"1\"");
    CHECK (vpos != std::string::npos);
    wrongVersionXml.replace (vpos, 11, "version=\"17\"");

    std::string outOfRangeXml = validInner;
    const auto tunePos = outOfRangeXml.find ("tune=\"");
    CHECK (tunePos != std::string::npos);
    const auto tuneEnd = outOfRangeXml.find ('"', tunePos + 6);
    outOfRangeXml.replace (tunePos + 6, tuneEnd - (tunePos + 6), "999.0");

    const std::vector<std::string> invalidPatches = {
        "not xml at all",
        "<OTHER id=\"" + bridge.id() + "\" kind=\"reza\" edit_rev=\"0\">" + validInner + "</OTHER>",
        wrapPatch ("wrong-instance-id", "reza", "0", validInner),
        wrapPatch (bridge.id(), "casal", "0", validInner),
        wrapPatch (bridge.id(), "reza", "", validInner),
        wrapPatch (bridge.id(), "reza", "1.5", validInner),
        wrapPatch (bridge.id(), "reza", "abc", validInner),
        "<PAZO_PATCH id=\"" + bridge.id() + "\" kind=\"reza\" edit_rev=\"0\"/>",
        wrapPatch (bridge.id(), "reza", "0", "<REZA version=\"1\"/>"),
        wrapPatch (bridge.id(), "reza", "0", wrongVersionXml),
        wrapPatch (bridge.id(), "reza", "0", outOfRangeXml),
        wrapPatch (bridge.id(), "reza", "0", validInner) + "<TRAILING/>",
    };

    const std::filesystem::path patchPath = tmp.liveDir / (bridge.id() + ".patch.xml");
    const std::filesystem::path ackPath = tmp.liveDir / (bridge.id() + ".ack.json");

    for (std::size_t i = 0; i < invalidPatches.size(); ++i)
    {
        std::error_code ec;
        std::filesystem::remove (ackPath, ec);
        CHECK (writeFileAtomically (patchPath, invalidPatches[i]));
        CHECK (pazo.bump (linkbus::Generation::push));
        const std::uint64_t pushGen = pazo.generation (linkbus::Generation::push);
        bridge.tick (t + static_cast<int64_t> ((i + 1) * 33));

        CHECK (! std::filesystem::exists (patchPath, ec));
        CHECK (std::filesystem::is_regular_file (ackPath, ec));
        CHECK (bridge.editRev() == 0u);
        CHECK (host.kitName == originalName);
        CHECK (GlobalUndoHistory::snapshotsEqual (host.bank.captureSnapshot(), originalSnap));

        const std::string ackText = readTextFile (ackPath);
        CHECK (ackText.find ("\"gen\":" + std::to_string (pushGen)) != std::string::npos);
        CHECK (ackText.find ("\"id\":\"" + bridge.id() + "\"") != std::string::npos);
        CHECK (ackText.find ("\"status\":\"error\"") != std::string::npos);
        CHECK (ackText.find ("\"message\":\"") != std::string::npos);
    }
}

#if REZA_HAS_PAZOLINK_HEADER
TEST (link_end_to_end_with_pazolink_protocol_on_isolated_segment)
{
    ScopedTestSegment seg;
    ScopedTempDir tmp;
    std::error_code ec;
    std::filesystem::create_directories (tmp.liveDir, ec);

    MockHost host;
    host.kitName = "Bridge E2E";

    std::atomic<bool> stopWorker { false };
    std::atomic<bool> started { false };
    std::string instanceId;

    // Run LiveBridge on a dedicated message-loop simulation thread so pazolink::run blocks cleanly waiting on it.
    LiveBridge bridge;
    std::thread messageLoop ([&]
    {
        bridge.start (host.adapter(), seg.name, tmp.liveDir, linkbus::nowMs());
        bridge.setTrack ("Reza Track", linkbus::nowMs());
        instanceId = bridge.id();
        started.store (true, std::memory_order_release);

        while (! stopWorker.load (std::memory_order_acquire))
        {
            bridge.tick (linkbus::nowMs());
            std::this_thread::sleep_for (std::chrono::milliseconds (15));
        }
        bridge.stop();
    });

    while (! started.load (std::memory_order_acquire))
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    // Wait until initial slot publish settles.
    for (int i = 0; i < 50 && bridge.slot() < 0; ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (5));

    pazolink::Options opts;
    opts.segment = seg.name;
    opts.liveDir = tmp.liveDir.u8string();
    opts.pullWaitMs = 1500;
    opts.pushWaitMs = 1500;
    opts.pollMs = 5;

    // 1. list
    const auto listRes = pazolink::run ("list", opts);
    CHECK (listRes.exitCode == pazolink::kExitOk);
    CHECK (listRes.json.find ("\"id\":\"" + instanceId + "\"") != std::string::npos);
    CHECK (listRes.json.find ("\"kind\":\"reza\"") != std::string::npos);
    CHECK (listRes.json.find ("\"track\":\"Reza Track\"") != std::string::npos);
    CHECK (listRes.json.find ("\"song_name\":\"Bridge E2E\"") != std::string::npos);
    CHECK (listRes.json.find ("\"edit_rev\":0") != std::string::npos);

    // 2. pull
    const auto pullRes = pazolink::run ("pull", opts);
    CHECK (pullRes.exitCode == pazolink::kExitOk);
    CHECK (pullRes.json.find ("\"file\":\"" + instanceId + ".xml\"") != std::string::npos);
    const std::filesystem::path snapPath = tmp.liveDir / (instanceId + ".xml");
    CHECK (std::filesystem::is_regular_file (snapPath, ec));

    // 3. push applied
    auto patchedSnap = factory_kits::byId ("classic-club")->build();
    patchedSnap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Tune))] = 5.0f;
    const std::string patchXml = wrapPatch (instanceId, "reza", "0", serializeStateXml (patchedSnap, "E2E Patched"));
    CHECK (writeFileAtomically (tmp.liveDir / (instanceId + ".patch.xml"), patchXml));

    const auto pushRes = pazolink::run ("push", opts);
    CHECK (pushRes.exitCode == pazolink::kExitOk);
    CHECK (pushRes.json.find ("\"status\":\"applied\"") != std::string::npos);
    CHECK (pushRes.json.find ("\"new_edit_rev\":1") != std::string::npos);

    // 4. push conflict (stale edit_rev=0)
    CHECK (writeFileAtomically (tmp.liveDir / (instanceId + ".patch.xml"), patchXml));
    const auto conflictRes = pazolink::run ("push", opts);
    CHECK (conflictRes.exitCode == pazolink::kExitOk);
    CHECK (conflictRes.json.find ("\"status\":\"conflict\"") != std::string::npos);
    CHECK (conflictRes.json.find ("\"current_edit_rev\":1") != std::string::npos);

    stopWorker.store (true, std::memory_order_release);
    messageLoop.join();

    CHECK (host.kitName == "E2E Patched");
    CHECK (std::fabs (host.bank.getVoice (0, VoiceParam::Tune) - 5.0f) < 1e-4f);
    CHECK (host.undoOnce());
    CHECK (host.kitName == "Bridge E2E");
}
#endif

#if ! defined(_WIN32)
TEST (link_end_to_end_with_installed_pazo_link_binary_when_bus_is_idle)
{
    const auto userData = valongo::userDataPath();
    if (userData.empty())
        return;

    const std::filesystem::path binPath = userData / "bin" / "pazo-link";
    std::error_code ec;
    if (! std::filesystem::is_regular_file (binPath, ec))
        return;

    // Only run against /valink1.<uid> when no live DAW plugin instances are active on the machine.
    ScopedTempDir tmp;
    std::filesystem::create_directories (tmp.liveDir, ec);
    const std::string envPrefix = "PAZO_LIVE_DIR=" + shellEscapeSingleQuotes (tmp.liveDir.string()) + " ";
    const std::string binCmd = shellEscapeSingleQuotes (binPath.string());

    std::string preListOut;
    int preListCode = -1;
    CHECK (runCommandCapture (envPrefix + binCmd + " list", preListOut, preListCode));
    if (preListCode != 0 || preListOut.find ("\"instances\":[]") == std::string::npos)
        return; // Live DAW instances present or bus unavailable; skip touching production segment.

    MockHost host;
    host.kitName = "Binary E2E";

    std::atomic<bool> stopWorker { false };
    std::atomic<bool> readyFlag { false };
    std::string instanceId;

    LiveBridge bridge;
    std::thread worker ([&]
    {
        // Empty segment arg -> resolves default "/valink1.<uid>"
        bridge.start (host.adapter(), {}, tmp.liveDir, linkbus::nowMs());
        bridge.setTrack ("Reza Binary Track", linkbus::nowMs());
        instanceId = bridge.id();
        readyFlag.store (true, std::memory_order_release);
        while (! stopWorker.load (std::memory_order_acquire))
        {
            bridge.tick (linkbus::nowMs());
            std::this_thread::sleep_for (std::chrono::milliseconds (15));
        }
        bridge.stop();
    });

    while (! readyFlag.load (std::memory_order_acquire))
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    for (int i = 0; i < 50 && bridge.slot() < 0; ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (5));

    std::string listOut;
    int listCode = -1;
    CHECK (runCommandCapture (envPrefix + binCmd + " list", listOut, listCode));
    CHECK (listCode == 0);
    CHECK (listOut.find ("\"id\":\"" + instanceId + "\"") != std::string::npos);
    CHECK (listOut.find ("\"kind\":\"reza\"") != std::string::npos);

    std::string pullOut;
    int pullCode = -1;
    CHECK (runCommandCapture (envPrefix + binCmd + " pull", pullOut, pullCode));
    CHECK (pullCode == 0);
    CHECK (pullOut.find ("\"file\":\"" + instanceId + ".xml\"") != std::string::npos);

    auto patchedSnap = factory_kits::byId ("classic-club")->build();
    patchedSnap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Glue))] = 33.0f;
    CHECK (writeFileAtomically (tmp.liveDir / (instanceId + ".patch.xml"),
                                wrapPatch (instanceId, "reza", "0", serializeStateXml (patchedSnap, "Binary Applied"))));

    std::string pushOut;
    int pushCode = -1;
    CHECK (runCommandCapture (envPrefix + binCmd + " push", pushOut, pushCode));
    CHECK (pushCode == 0);
    CHECK (pushOut.find ("\"status\":\"applied\"") != std::string::npos);
    CHECK (pushOut.find ("\"new_edit_rev\":1") != std::string::npos);

    stopWorker.store (true, std::memory_order_release);
    worker.join();

    // Verify clean vacate on /valink1.<uid> (back to empty instances list).
    std::string postListOut;
    int postListCode = -1;
    CHECK (runCommandCapture (envPrefix + binCmd + " list", postListOut, postListCode));
    CHECK (postListCode == 0);
    CHECK (postListOut.find ("\"instances\":[]") != std::string::npos);
}
#endif
