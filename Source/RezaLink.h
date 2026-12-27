#pragma once

// Reza live Link bus integration and Pull/Push protocol for Pazo (twin of the Casal and Trado ones).
// Pure C++17 (no JUCE dependency). Message-thread ONLY: processBlock NEVER touches LinkBus, LiveBridge, or disk.

#include "LinkBus.h"
#include "RezaParams.h"
#include "RezaSessionTools.h"
#include "RezaState.h"
#include "RezaXml.h"
#include "ValongoPaths.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#if defined(__APPLE__)
#include <stdlib.h> // arc4random
#elif defined(_WIN32)
#include <process.h> // _getpid
#else
#include <unistd.h>
#endif

namespace reza::live
{

inline constexpr int kTimerIntervalMs = 33; // <= 50 ms message-thread poll cadence

inline bool isSafeId (std::string_view id) noexcept
{
    if (id.empty() || id.size() > linkbus::kIdBytes || id == "." || id == "..")
        return false;
    return std::all_of (id.begin(), id.end(), [] (char c) noexcept
    {
        return (c >= 'a' && c <= 'z')
            || (c >= 'A' && c <= 'Z')
            || (c >= '0' && c <= '9')
            || c == '.' || c == '_' || c == '-';
    });
}

inline std::string makeInstanceId()
{
    static std::atomic<uint64_t> counter { 0u };
    const uint64_t seq = counter.fetch_add (1u, std::memory_order_relaxed) + 1u;
#if defined(__APPLE__)
    const uint32_t r0 = arc4random();
    const uint32_t r1 = arc4random();
#else
    const uint32_t r0 = linkbus::makeToken(); // random: two instances may start in the same millisecond
#if defined(_WIN32)
    const uint32_t r1 = static_cast<uint32_t> (_getpid());
#else
    const uint32_t r1 = static_cast<uint32_t> (getpid());
#endif
#endif
    char buf[linkbus::kIdBytes + 1] {};
    std::snprintf (buf, sizeof (buf), "reza-%08x%08x-%04llx",
                   r0, r1, static_cast<unsigned long long> (seq & 0xffffu));
    return std::string (buf);
}

inline std::string trimAscii (std::string_view sv)
{
    while (! sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n'))
        sv.remove_prefix (1);
    while (! sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n'))
        sv.remove_suffix (1);
    return std::string (sv);
}

inline std::filesystem::path resolveLiveDirectory (const std::filesystem::path& appSupportLiveFallback = {})
{
    if (const auto envLive = valongo::environmentPath ("PAZO_LIVE_DIR"); ! envLive.empty())
    {
        const std::string trimmed = trimAscii (envLive.u8string());
        if (! trimmed.empty())
            return std::filesystem::u8path (trimmed);
    }
    if (! appSupportLiveFallback.empty())
        return appSupportLiveFallback;
    const auto userData = valongo::userDataPath();
    return userData.empty() ? userData : userData / "live";
}

// Instance state tracked for monotonic editRev bumps: everything serialized in <REZA version="1">.
struct TrackedState
{
    KitSnapshot snapshot = KitSnapshot::makeDefault();
    std::string kitName;
    CcSettings cc;

    bool operator== (const TrackedState& other) const noexcept
    {
        if (kitName != other.kitName
            || cc.ccVoice != other.cc.ccVoice
            || cc.entries.size() != other.cc.entries.size())
        {
            return false;
        }
        for (std::size_t i = 0; i < cc.entries.size(); ++i)
        {
            if (cc.entries[i].cc != other.cc.entries[i].cc
                || cc.entries[i].kind != other.cc.entries[i].kind
                || cc.entries[i].param != other.cc.entries[i].param)
            {
                return false;
            }
        }
        return GlobalUndoHistory::snapshotsEqual (snapshot, other.snapshot);
    }

    bool operator!= (const TrackedState& other) const noexcept
    {
        return ! (*this == other);
    }
};

inline std::string wrapPullSnapshotXml (uint64_t gen,
                                        std::string_view id,
                                        uint32_t editRev,
                                        std::string_view track,
                                        std::string_view songName,
                                        bool playing,
                                        const std::string& innerRezaXml)
{
    std::ostringstream oss;
    oss.imbue (std::locale::classic());
    oss << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<PAZO_LIVE gen=\"" << gen << '"'
        << " id=\"" << xml::escapeXmlAttr (std::string (id)) << '"'
        << " kind=\"reza\""
        << " edit_rev=\"" << editRev << '"'
        << " track=\"" << xml::escapeXmlAttr (std::string (track)) << '"'
        << " song_name=\"" << xml::escapeXmlAttr (std::string (songName)) << '"'
        << " playing=\"" << (playing ? "true" : "false") << "\">\n"
        << innerRezaXml;
    if (innerRezaXml.empty() || innerRezaXml.back() != '\n')
        oss << '\n';
    oss << "</PAZO_LIVE>\n";
    return oss.str();
}

struct ParsedPatch
{
    long long editRev = 0;
    std::string innerRezaXml;
};

// Strictly parses <PAZO_PATCH id="..." kind="reza" edit_rev="..."><REZA ...>...</REZA></PAZO_PATCH>.
// Validates root tag, matching id (when present), kind == "reza" (when present), and integer edit_rev.
inline bool parsePatchXml (const std::string& patchXml,
                           std::string_view expectedId,
                           ParsedPatch& outPatch,
                           std::string& outError)
{
    if (patchXml.empty())
    {
        outError = "The patch file is empty.";
        return false;
    }

    xml::MiniXmlParser parser (patchXml);
    xml::XmlTag rootTag;
    if (! parser.parseNextTag (rootTag))
    {
        outError = "The patch is not valid XML.";
        return false;
    }
    if (rootTag.isClosing || rootTag.isSelfClosing || rootTag.name != "PAZO_PATCH")
    {
        outError = "The patch root element must be <PAZO_PATCH>.";
        return false;
    }

    if (const auto idIt = rootTag.attrs.find ("id"); idIt != rootTag.attrs.end())
    {
        if (idIt->second != expectedId)
        {
            outError = "The patch is for another instance.";
            return false;
        }
    }

    if (const auto kindIt = rootTag.attrs.find ("kind"); kindIt != rootTag.attrs.end())
    {
        if (kindIt->second != "reza")
        {
            outError = "The patch is not for Reza.";
            return false;
        }
    }

    const auto revIt = rootTag.attrs.find ("edit_rev");
    if (revIt == rootTag.attrs.end())
    {
        outError = "The patch is missing edit_rev.";
        return false;
    }
    long long parsedRev = 0;
    if (! xml::parseStrictInt64 (revIt->second, parsedRev))
    {
        outError = "The patch edit_rev is not an integer.";
        return false;
    }

    if (! parser.skipPrologAndComments())
    {
        outError = "Malformed XML inside <PAZO_PATCH>.";
        return false;
    }
    const std::size_t rezaStart = parser.cursor();

    xml::XmlTag childTag;
    if (! parser.parseNextTag (childTag) || childTag.isClosing || childTag.name != "REZA")
    {
        outError = "The patch <PAZO_PATCH> is missing a <REZA> element.";
        return false;
    }

    if (! childTag.isSelfClosing)
    {
        std::vector<std::string> stack;
        stack.push_back (childTag.name);
        while (! stack.empty())
        {
            xml::XmlTag inner;
            if (! parser.parseNextTag (inner))
            {
                outError = "Unterminated <REZA> element inside patch.";
                return false;
            }
            if (inner.isClosing)
            {
                if (inner.name != stack.back())
                {
                    outError = "Mismatched closing tag inside <REZA> patch.";
                    return false;
                }
                stack.pop_back();
            }
            else if (! inner.isSelfClosing)
            {
                stack.push_back (inner.name);
            }
        }
    }
    const std::size_t rezaEnd = parser.cursor();

    xml::XmlTag closeRoot;
    if (! parser.parseNextTag (closeRoot) || ! closeRoot.isClosing || closeRoot.name != "PAZO_PATCH")
    {
        outError = "Unexpected elements or missing </PAZO_PATCH> closing tag.";
        return false;
    }
    if (! parser.skipPrologAndComments() || ! parser.atEnd())
    {
        outError = "Unexpected trailing content after </PAZO_PATCH>.";
        return false;
    }

    outPatch.editRev = parsedRev;
    outPatch.innerRezaXml = patchXml.substr (rezaStart, rezaEnd - rezaStart);
    return true;
}

inline std::string quoteJson (std::string_view s)
{
    std::string out = "\"";
    out.reserve (s.size() + 4);
    for (const char c : s)
    {
        const unsigned char uc = static_cast<unsigned char> (c);
        if (c == '"' || c == '\\')
        {
            out.push_back ('\\');
            out.push_back (c);
        }
        else if (c == '\b') out += "\\b";
        else if (c == '\f') out += "\\f";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (uc < 0x20u)
        {
            char buf[8];
            std::snprintf (buf, sizeof (buf), "\\u%04x", static_cast<unsigned> (uc));
            out += buf;
        }
        else
        {
            out.push_back (c);
        }
    }
    out.push_back ('"');
    return out;
}

inline std::string formatAppliedAckJson (uint64_t gen, std::string_view id, uint32_t newEditRev)
{
    std::ostringstream oss;
    oss.imbue (std::locale::classic());
    oss << "{\"gen\":" << gen
        << ",\"id\":" << quoteJson (id)
        << ",\"status\":\"applied\""
        << ",\"new_edit_rev\":" << newEditRev
        << "}\n";
    return oss.str();
}

inline std::string formatConflictAckJson (uint64_t gen, std::string_view id, uint32_t currentEditRev)
{
    std::ostringstream oss;
    oss.imbue (std::locale::classic());
    oss << "{\"gen\":" << gen
        << ",\"id\":" << quoteJson (id)
        << ",\"status\":\"conflict\""
        << ",\"current_edit_rev\":" << currentEditRev
        << "}\n";
    return oss.str();
}

inline std::string formatErrorAckJson (uint64_t gen, std::string_view id, std::string_view message)
{
    std::ostringstream oss;
    oss.imbue (std::locale::classic());
    oss << "{\"gen\":" << gen
        << ",\"id\":" << quoteJson (id)
        << ",\"status\":\"error\""
        << ",\"message\":" << quoteJson (message)
        << "}\n";
    return oss.str();
}

inline bool writeFileAtomically (const std::filesystem::path& target, const std::string& content)
{
    std::error_code ec;
    const auto parent = target.parent_path();
    if (! parent.empty() && ! std::filesystem::exists (parent, ec))
    {
        if (! std::filesystem::create_directories (parent, ec))
            return false;
    }

    auto tmp = target;
    tmp += ".tmp";
    {
        std::ofstream out (tmp, std::ios::binary | std::ios::trunc);
        if (! out.is_open())
            return false;
        out.write (content.data(), static_cast<std::streamsize> (content.size()));
        out.flush();
        if (! out.good())
        {
            out.close();
            std::filesystem::remove (tmp, ec);
            return false;
        }
    }

#if defined(_WIN32)
    // Replaces the target in one step; std::filesystem::rename does not promise that over an existing file on Windows.
    if (! MoveFileExW (tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        std::filesystem::remove (tmp, ec);
        return false;
    }
#else
    std::filesystem::rename (tmp, target, ec);
    if (ec)
    {
        std::filesystem::remove (tmp, ec);
        return false;
    }
#endif
    return true;
}

inline bool readFileToString (const std::filesystem::path& path, std::string& out)
{
    std::ifstream in (path, std::ios::binary);
    if (! in.is_open())
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    if (in.bad())
        return false;
    out = ss.str();
    return true;
}

// Message-thread Link bus bridge for one Reza instance.
class LiveBridge
{
public:
    struct HostAdapter
    {
        std::function<TrackedState()> captureState;
        std::function<bool (const KitSnapshot&, const std::string&)> applyPazoPatch;
        std::function<bool()> isPlaying;
    };

    LiveBridge() = default;
    ~LiveBridge() { stop(); }
    LiveBridge (const LiveBridge&) = delete;
    LiveBridge& operator= (const LiveBridge&) = delete;

    void start (HostAdapter adapter,
                std::string segment = {},
                std::filesystem::path liveDirectory = {},
                int64_t nowMs = linkbus::nowMs(),
                std::string customId = {})
    {
        stop();

        adapter_ = std::move (adapter);
        if (! customId.empty() && isSafeId (customId))
            id_ = std::move (customId);
        else
            id_ = makeInstanceId();

        if (! segment.empty() && segment.size() <= linkbus::kMaxSegmentName)
        {
            segmentName_ = std::move (segment);
        }
        else
        {
            char segBuf[linkbus::kMaxSegmentName + 1] {};
            if (linkbus::defaultSegmentName (segBuf))
                segmentName_ = segBuf;
            else
                segmentName_.clear();
        }

        liveDir_ = liveDirectory.empty() ? resolveLiveDirectory() : std::move (liveDirectory);
        editRev_ = 0u;
        playing_ = adapter_.isPlaying ? adapter_.isPlaying() : false;
        if (adapter_.captureState)
            trackedSeen_ = adapter_.captureState();
        else
            trackedSeen_ = {};

        token_ = linkbus::makeToken();
        slot_ = -1;
        std::memset (&published_, 0, sizeof (published_));
        reapMemory_ = {};
        lastHeartbeatAt_ = 0;
        pullWatch_.rebase (bus_, linkbus::Generation::pull);
        pushWatch_.rebase (bus_, linkbus::Generation::push);
        started_ = true;

        if (! segmentName_.empty())
        {
            bus_.open (segmentName_.c_str(), nowMs);
            if (bus_.ready())
            {
                pullWatch_.rebase (bus_, linkbus::Generation::pull);
                pushWatch_.rebase (bus_, linkbus::Generation::push);
                bus_.reap (nowMs, reapMemory_);
                publishPresenceIfNeeded (nowMs, true);
            }
        }
    }

    void stop()
    {
        if (slot_ >= 0 && bus_.ready())
            bus_.vacate (slot_, token_);
        slot_ = -1;
        bus_.close();
        pullWatch_.rebase (bus_, linkbus::Generation::pull);
        pushWatch_.rebase (bus_, linkbus::Generation::push);
        std::memset (&published_, 0, sizeof (published_));
        lastHeartbeatAt_ = 0;
        started_ = false;
    }

    void setTrack (std::string newTrack, int64_t nowMs = linkbus::nowMs())
    {
        if (track_ == newTrack)
            return;
        track_ = std::move (newTrack);
        if (started_ && bus_.ready())
            publishPresenceIfNeeded (nowMs, false);
    }

    void notifyStateChanged (int64_t nowMs = linkbus::nowMs())
    {
        if (! started_ || applyingPatch_)
            return;
        if (adapter_.isPlaying)
            playing_ = adapter_.isPlaying();
        const bool revBumped = refreshEditRev();
        if (bus_.ready() && (revBumped || presenceChanged()))
            publishPresenceIfNeeded (nowMs, false);
    }

    void tick (int64_t nowMs = linkbus::nowMs())
    {
        if (! started_)
            return;

        if (adapter_.isPlaying)
            playing_ = adapter_.isPlaying();
        refreshEditRev();

        const bool wasReady = bus_.ready();
        if (bus_.state() == linkbus::OpenState::closed && ! segmentName_.empty())
            bus_.open (segmentName_.c_str(), nowMs);
        else if (bus_.state() == linkbus::OpenState::waiting)
            bus_.poll (nowMs);

        if (! bus_.ready())
            return;

        if (! wasReady)
        {
            pullWatch_.rebase (bus_, linkbus::Generation::pull);
            pushWatch_.rebase (bus_, linkbus::Generation::push);
        }

        if (slot_ < 0 || lastHeartbeatAt_ == 0 || nowMs - lastHeartbeatAt_ >= linkbus::kHeartbeatMs)
        {
            lastHeartbeatAt_ = nowMs;
            bus_.reap (nowMs, reapMemory_);
            if (slot_ >= 0 && ! bus_.beat (slot_, token_, nowMs))
                slot_ = -1;
        }

        publishPresenceIfNeeded (nowMs, false);

        if (pullWatch_.poll (bus_, linkbus::Generation::pull) == linkbus::GenerationWatch::Poll::changed)
            handlePull (bus_.generation (linkbus::Generation::pull), nowMs);

        if (pushWatch_.poll (bus_, linkbus::Generation::push) == linkbus::GenerationWatch::Poll::changed)
            handlePush (bus_.generation (linkbus::Generation::push), nowMs);
    }

    bool isStarted() const noexcept { return started_; }
    bool isBusReady() const noexcept { return bus_.ready(); }
    const std::string& id() const noexcept { return id_; }
    const std::string& segmentName() const noexcept { return segmentName_; }
    const std::filesystem::path& liveDirectory() const noexcept { return liveDir_; }
    const std::string& track() const noexcept { return track_; }
    const std::string& songName() const noexcept { return trackedSeen_.kitName; }
    bool playing() const noexcept { return playing_; }
    uint32_t editRev() const noexcept { return editRev_; }
    int slot() const noexcept { return slot_; }
    uint64_t presencePublishCount() const noexcept { return presencePublishCount_; }
    uint64_t diskIoCount() const noexcept { return diskIoCount_; }
    uint64_t pullHandledCount() const noexcept { return pullHandledCount_; }
    uint64_t pushHandledCount() const noexcept { return pushHandledCount_; }
    const linkbus::Bus& bus() const noexcept { return bus_; }

private:
    bool refreshEditRev()
    {
        if (! adapter_.captureState)
            return false;
        TrackedState nowState = adapter_.captureState();
        if (nowState == trackedSeen_)
            return false;
        trackedSeen_ = std::move (nowState);
        ++editRev_;
        return true;
    }

    linkbus::Presence buildDesiredPresence() const noexcept
    {
        linkbus::Presence p {};
        linkbus::makePresence (p, id_, linkbus::Kind::reza, 0, track_, "", "", trackedSeen_.kitName);
        linkbus::setLiveState (p, 0, false, playing_, editRev_);
        return p;
    }

    bool presenceChanged() const noexcept
    {
        if (slot_ < 0)
            return true;
        const linkbus::Presence desired = buildDesiredPresence();
        return std::memcmp (&published_, &desired, sizeof (desired)) != 0;
    }

    void publishPresenceIfNeeded (int64_t nowMs, bool forceBeat)
    {
        if (! bus_.ready())
            return;

        const linkbus::Presence desired = buildDesiredPresence();
        if (slot_ < 0)
        {
            if (token_ == 0)
                token_ = linkbus::makeToken();
            slot_ = bus_.claim (token_, nowMs, desired);
            if (slot_ >= 0)
            {
                published_ = desired;
                lastHeartbeatAt_ = nowMs;
                ++presencePublishCount_;
            }
            return;
        }

        if (std::memcmp (&published_, &desired, sizeof (desired)) != 0)
        {
            const auto res = bus_.publish (slot_, token_, desired);
            if (res == linkbus::WriteResult::ok)
            {
                published_ = desired;
                ++presencePublishCount_;
            }
            else if (res == linkbus::WriteResult::lost)
            {
                slot_ = bus_.claim (token_, nowMs, desired);
                if (slot_ >= 0)
                {
                    published_ = desired;
                    lastHeartbeatAt_ = nowMs;
                    ++presencePublishCount_;
                }
            }
        }

        if (forceBeat && slot_ >= 0)
        {
            if (bus_.beat (slot_, token_, nowMs))
                lastHeartbeatAt_ = nowMs;
            else
                slot_ = -1;
        }
    }

    void handlePull (uint64_t gen, int64_t nowMs)
    {
        if (liveDir_.empty() || ! isSafeId (id_))
            return;

        if (refreshEditRev())
            publishPresenceIfNeeded (nowMs, false);

        const std::string innerXml = serializeStateXml (trackedSeen_.snapshot, trackedSeen_.kitName, trackedSeen_.cc);
        const std::string wrapped = wrapPullSnapshotXml (gen, id_, editRev_, track_, trackedSeen_.kitName, playing_, innerXml);
        const auto target = liveDir_ / (id_ + ".xml");
        ++diskIoCount_;
        if (writeFileAtomically (target, wrapped))
            ++pullHandledCount_;
    }

    void handlePush (uint64_t gen, int64_t nowMs)
    {
        if (liveDir_.empty() || ! isSafeId (id_))
            return;

        const auto patchPath = liveDir_ / (id_ + ".patch.xml");
        std::error_code ec;
        if (! std::filesystem::is_regular_file (patchPath, ec))
            return; // Only instances with a patch file participate; zero disk writes when absent

        ++diskIoCount_;
        std::string patchText;
        const bool readOk = readFileToString (patchPath, patchText);
        std::filesystem::remove (patchPath, ec);

        if (refreshEditRev())
            publishPresenceIfNeeded (nowMs, false);

        const auto ackPath = liveDir_ / (id_ + ".ack.json");
        auto writeAck = [&] (const std::string& json)
        {
            ++diskIoCount_;
            if (writeFileAtomically (ackPath, json))
                ++pushHandledCount_;
        };

        if (! readOk)
        {
            writeAck (formatErrorAckJson (gen, id_, "Failed to read patch file."));
            return;
        }

        ParsedPatch parsed;
        std::string parseError;
        if (! parsePatchXml (patchText, id_, parsed, parseError))
        {
            writeAck (formatErrorAckJson (gen, id_, parseError));
            return;
        }

        if (parsed.editRev != static_cast<long long> (editRev_))
        {
            writeAck (formatConflictAckJson (gen, id_, editRev_));
            return;
        }

        KitSnapshot nextSnap;
        std::string nextKitName;
        if (! deserializeStateXml (parsed.innerRezaXml, nextSnap, nextKitName))
        {
            writeAck (formatErrorAckJson (gen, id_, "Invalid <REZA> state XML."));
            return;
        }

        bool applied = false;
        {
            struct ApplyGuard
            {
                bool& flag;
                explicit ApplyGuard (bool& f) noexcept : flag (f) { flag = true; }
                ~ApplyGuard() { flag = false; }
            } guard (applyingPatch_);

            applied = adapter_.applyPazoPatch && adapter_.applyPazoPatch (nextSnap, nextKitName);
        }

        if (! applied)
        {
            writeAck (formatErrorAckJson (gen, id_, "Failed to apply patch."));
            return;
        }

        if (adapter_.captureState)
            trackedSeen_ = adapter_.captureState();
        ++editRev_;
        publishPresenceIfNeeded (nowMs, false);
        writeAck (formatAppliedAckJson (gen, id_, editRev_));
    }

    HostAdapter adapter_;
    linkbus::Bus bus_;
    linkbus::GenerationWatch pullWatch_;
    linkbus::GenerationWatch pushWatch_;
    linkbus::ReapMemory reapMemory_ {};
    linkbus::Presence published_ {};

    std::string id_;
    std::string segmentName_;
    std::filesystem::path liveDir_;
    std::string track_;
    TrackedState trackedSeen_;

    uint32_t token_ = 0u;
    int slot_ = -1;
    uint32_t editRev_ = 0u;
    bool playing_ = false;
    bool started_ = false;
    bool applyingPatch_ = false;
    int64_t lastHeartbeatAt_ = 0;

    uint64_t presencePublishCount_ = 0u;
    uint64_t diskIoCount_ = 0u;
    uint64_t pullHandledCount_ = 0u;
    uint64_t pushHandledCount_ = 0u;
};

} // namespace reza::live
