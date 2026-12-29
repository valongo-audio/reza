#pragma once

// Shared-memory Link bus for the suite (Casal and Trado publish and read it). No JUCE.
//
// One fixed-size shared-memory segment (the "1" in its name is the layout version). On macOS and Linux it is the POSIX segment
// "/valink1.<uid>" (the uid separates the machine's users, because shm_open names are system-wide); on Windows it is the named
// file mapping "Local\\valink1", already private to the logon session. It carries:
//   - per-instance presence slots (owner token, heartbeat and, under a seqlock, id / kind / playAs / active part / song mode /
//     playing / edit revision / track / song), and
//   - four generation counters. Mailbox (link.json) and harmony (link-harmony.json): whoever writes one of those files bumps
//     its counter after the rename; the others read the file only when the counter changes. Pull and push: pazo-link bumps them
//     to ask the live instances for a snapshot, or to say their patches are waiting.
//
// Layout: a 4 KiB header (magic, version, slot count and size, init state, the four generations, each on its own cache line,
// and the reserved shared musical state) and 64 slots of 1 KiB: 69 632 bytes. Fresh shared memory is zero, and zero is a valid empty bus (free slots, generations 0).
//
// Threads: the plugins use the bus from the message thread only; processBlock never touches it. Even so, everything except
// open() / close() (which make system calls) is allocation-free and lock-free: atomics on fixed memory, fixed-size copies and
// bounded retries (a reader tries a slot at most kReadAttempts times; a writer never waits for another writer).
// Nobody calls shm_unlink in production: an instance that closes cannot know whether others remain (the segment, 68 KiB of kernel
// memory, lasts until the machine restarts). Tests use their own segment names and remove them with unlinkSegment().
// A Windows mapping is different: it disappears when its last handle closes (so each Bus keeps its handle while it is mapped), and
// unlinkSegment() has nothing to remove there.
//
// The mapped memory is accessed through reinterpret_cast as the structs below: they hold only lock-free, address-free atomics and
// plain bytes, so two mappings (in one process or in two) see the same values.

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>

#if defined(_WIN32)
// NOGDI keeps GDI's global names (Rectangle, ERROR...) away from the plug-in code that includes this header.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef NOGDI
#define NOGDI
#endif
#include <windows.h>
#include <bcrypt.h>
#ifdef _MSC_VER
#pragma comment(lib, "bcrypt.lib")
#endif
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif

#if defined(__APPLE__)
#include <stdlib.h> // arc4random
#elif defined(__linux__)
#include <sys/random.h> // getrandom
#endif

namespace linkbus
{
inline constexpr uint32_t kMagic = 0x42574c50u;   // "PLWB" read as little-endian bytes
inline constexpr uint32_t kLayoutVersion = 1;     // also the digit in the segment name
inline constexpr int kSlots = 64;
inline constexpr size_t kHeaderBytes = 4096;
inline constexpr size_t kSlotBytes = 1024;
inline constexpr size_t kSegmentBytes = kHeaderBytes + kSlots * kSlotBytes; // 69 632

inline constexpr int64_t kHeartbeatMs = 1000;     // the owner refreshes its heartbeat this often
inline constexpr int64_t kTtlMs = 3500;           // a slot counts as live with a heartbeat at most this old
inline constexpr int64_t kDeadMs = 30000;         // any instance frees a slot whose heartbeat is older than this
inline constexpr int kReadAttempts = 4;           // seqlock read attempts per slot and tick
inline constexpr int64_t kOpenWaitMs = 2000;      // how long open() waits (over later ticks) for another opener to finish the header

// Field capacities (bytes). A string that fills its field exactly has no terminating NUL.
inline constexpr size_t kIdBytes = 32;
inline constexpr size_t kTrackBytes = 128;
inline constexpr size_t kSongPathBytes = 512;     // = linkbox::kMaxSongPath
inline constexpr size_t kSongFactoryBytes = 128;
inline constexpr size_t kSongNameBytes = 128;

// macOS PSHMNAMLEN: a shm_open name has at most 31 characters. "/valink1." plus 10 decimal digits of a uint32 uid is 19.
// The other systems accept longer names, but the bus refuses them too: one rule everywhere.
inline constexpr size_t kMaxSegmentName = 31;
inline constexpr char kSegmentPrefix[] = "/valink1.";
static_assert (sizeof (kSegmentPrefix) - 1 + 10 <= kMaxSegmentName, "segment name must fit PSHMNAMLEN");
inline constexpr char kWindowsSegmentName[] = "Local\\valink1";
static_assert (sizeof (kWindowsSegmentName) - 1 <= kMaxSegmentName, "segment name must fit kMaxSegmentName");

// Lock-free atomics are address-free on x86_64: the condition for sharing them between processes.
static_assert (std::atomic<uint32_t>::is_always_lock_free, "uint32 atomics must be lock-free to live in shared memory");
static_assert (std::atomic<uint64_t>::is_always_lock_free, "uint64 atomics must be lock-free to live in shared memory");
static_assert (sizeof (std::atomic<uint32_t>) == 4 && sizeof (std::atomic<uint64_t>) == 8, "atomics must be plain words");

enum class Kind : uint8_t
{
    none = 0,
    casal = 1,
    trado = 2,
    reza = 3     // reserved: Reza joins in a second phase with the same protocol
};

// The content of a slot: plain bytes, copied whole under the seqlock. Strings are NUL-padded.
struct Presence
{
    char id[kIdBytes];
    Kind kind;
    uint8_t playAs;       // 0 = Chords, 1 = Arpeggio, 2 = Notes
    uint8_t activePart;   // 0-based index of the selected part
    uint8_t songMode;     // 0 = Loop, 1 = Song
    uint8_t playing;      // 1 while the host transport runs
    uint8_t reserved[3];
    uint32_t editRev;     // goes up on every change of the instance's state: user edit, Pazo patch or undo
    uint8_t reserved2[4]; // keeps the size a multiple of 8 without implicit padding
    char track[kTrackBytes];
    char songPath[kSongPathBytes];
    char songFactory[kSongFactoryBytes];
    char songName[kSongNameBytes];

    static std::string_view view (const char* field, size_t capacity) noexcept
    {
        size_t n = 0;
        while (n < capacity && field[n] != '\0')
            ++n;
        return { field, n };
    }

    std::string_view idView() const noexcept { return view (id, kIdBytes); }
    std::string_view trackView() const noexcept { return view (track, kTrackBytes); }
    std::string_view songPathView() const noexcept { return view (songPath, kSongPathBytes); }
    std::string_view songFactoryView() const noexcept { return view (songFactory, kSongFactoryBytes); }
    std::string_view songNameView() const noexcept { return view (songName, kSongNameBytes); }
};

inline constexpr size_t kPresenceWords = sizeof (Presence) / sizeof (uint64_t);
static_assert (std::is_trivially_copyable_v<Presence> && std::is_standard_layout_v<Presence>);
static_assert (sizeof (Presence) == 944 && sizeof (Presence) % sizeof (uint64_t) == 0, "Presence is copied as whole 64-bit words");

namespace detail
{
inline void copyField (char* dst, size_t capacity, std::string_view s) noexcept
{
    std::memset (dst, 0, capacity);
    std::memcpy (dst, s.data(), s.size());
}

// Longest prefix of s with at most `capacity` bytes that does not end inside a UTF-8 sequence.
inline std::string_view utf8Prefix (std::string_view s, size_t capacity) noexcept
{
    if (s.size() <= capacity)
        return s;
    size_t n = capacity;
    while (n > 0 && (static_cast<unsigned char> (s[n]) & 0xC0u) == 0x80u) // s[n] is the first byte left out
        --n;
    return s.substr (0, n);
}
} // namespace detail

// Builds a slot's content with the bus rules: an empty or too-long id is not published (returns false); a track that does not fit
// is published empty; a song path or factory id that does not fit leaves the instance without a song (path, factory and name
// all empty); the name, only shown, is cut at a UTF-8 boundary. The live state is left at zero (setLiveState). No allocation.
inline bool makePresence (Presence& out, std::string_view id, Kind kind, int playAs, std::string_view track,
                          std::string_view songPath, std::string_view songFactory, std::string_view songName) noexcept
{
    std::memset (&out, 0, sizeof (out));
    if (id.empty() || id.size() > kIdBytes)
        return false;

    detail::copyField (out.id, kIdBytes, id);
    out.kind = kind;
    out.playAs = static_cast<uint8_t> (playAs < 0 ? 0 : (playAs > 2 ? 2 : playAs));
    if (track.size() <= kTrackBytes)
        detail::copyField (out.track, kTrackBytes, track);
    if (songPath.size() <= kSongPathBytes && songFactory.size() <= kSongFactoryBytes)
    {
        detail::copyField (out.songPath, kSongPathBytes, songPath);
        detail::copyField (out.songFactory, kSongFactoryBytes, songFactory);
        detail::copyField (out.songName, kSongNameBytes, detail::utf8Prefix (songName, kSongNameBytes));
    }
    return true;
}

// The fields of a slot that follow the instance while it plays and is edited; call it after makePresence.
inline void setLiveState (Presence& p, int activePart, bool songMode, bool playing, uint32_t editRev) noexcept
{
    p.activePart = static_cast<uint8_t> (activePart < 0 ? 0 : (activePart > 255 ? 255 : activePart));
    p.songMode = songMode ? 1 : 0;
    p.playing = playing ? 1 : 0;
    p.editRev = editRev;
}

// --- Shared layout ---------------------------------------------------------------------------------------------------------

// Reserved for the live Kit Key and shared energy: nobody reads or writes it yet. In each word 0 = not published (so a
// fresh bus says nothing) and any other value is the value plus one.
struct SharedMusic
{
    std::atomic<uint32_t> root;
    std::atomic<uint32_t> scale;
    std::atomic<uint32_t> energy;
};

struct Header
{
    alignas (64) std::atomic<uint32_t> magic;
    std::atomic<uint32_t> version;
    std::atomic<uint32_t> slotCount;
    std::atomic<uint32_t> slotBytes;
    std::atomic<uint32_t> initState;           // 0 = blank, 1 = an opener is writing the constants, 2 = ready
    alignas (64) std::atomic<uint64_t> mailboxGeneration;
    alignas (64) std::atomic<uint64_t> harmonyGeneration;
    alignas (64) std::atomic<uint64_t> pullGeneration;
    alignas (64) std::atomic<uint64_t> pushGeneration;
    alignas (64) SharedMusic music;
    char reserved[kHeaderBytes - 320 - sizeof (SharedMusic)];
};

struct Slot
{
    alignas (64) std::atomic<uint32_t> owner;  // 0 = free; otherwise the owner's random token
    std::atomic<uint32_t> sequence;            // seqlock: odd while the content is being written
    std::atomic<uint64_t> heartbeat;           // CLOCK_UPTIME_RAW milliseconds; outside the seqlock (a 64-bit atomic is indivisible)
    alignas (64) std::atomic<uint64_t> words[kPresenceWords]; // the Presence, as relaxed 64-bit words
    char reserved[kSlotBytes - 64 - kPresenceWords * sizeof (uint64_t)];
};

struct Segment
{
    Header header;
    Slot slots[kSlots];
};

static_assert (std::is_standard_layout_v<Header> && std::is_standard_layout_v<Slot> && std::is_standard_layout_v<Segment>);
static_assert (sizeof (Header) == kHeaderBytes && offsetof (Header, mailboxGeneration) == 64 && offsetof (Header, harmonyGeneration) == 128);
static_assert (offsetof (Header, pullGeneration) == 192 && offsetof (Header, pushGeneration) == 256 && offsetof (Header, music) == 320);
static_assert (offsetof (Presence, editRev) == 40 && offsetof (Presence, track) == 48);
static_assert (sizeof (Slot) == kSlotBytes && offsetof (Slot, words) == 64);
static_assert (sizeof (Segment) == kSegmentBytes && offsetof (Segment, slots) == kHeaderBytes);

// --- Helpers ---------------------------------------------------------------------------------------------------------------

// Milliseconds of a clock that is the same in every process and stopped while the machine sleeps (waking does not kill every
// slot): CLOCK_UPTIME_RAW on macOS, the unbiased interrupt time on Windows, CLOCK_MONOTONIC on Linux.
inline int64_t nowMs() noexcept
{
#if defined(__APPLE__)
    return static_cast<int64_t> (clock_gettime_nsec_np (CLOCK_UPTIME_RAW) / 1000000u);
#elif defined(_WIN32)
    ULONGLONG hundredNs = 0;
    QueryUnbiasedInterruptTime (&hundredNs);
    return static_cast<int64_t> (hundredNs / 10000u);
#else
    timespec ts {};
    clock_gettime (CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t> (ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
#endif
}

// How old a heartbeat is; a heartbeat from the "future" (another process's clock read a moment later) counts as 0.
inline int64_t ageMs (uint64_t heartbeat, int64_t now) noexcept
{
    const int64_t age = now - static_cast<int64_t> (heartbeat);
    return age < 0 ? 0 : age;
}

inline bool isLiveHeartbeat (uint64_t heartbeat, int64_t now, int64_t ttlMs = kTtlMs) noexcept
{
    return heartbeat != 0 && ageMs (heartbeat, now) <= ttlMs;
}

// A random owner token, never 0.
inline uint32_t makeToken() noexcept
{
    uint32_t t = 0;
    while (t == 0)
    {
#if defined(__APPLE__)
        t = arc4random();
#elif defined(_WIN32)
        if (! BCRYPT_SUCCESS (BCryptGenRandom (nullptr, reinterpret_cast<PUCHAR> (&t), sizeof (t), BCRYPT_USE_SYSTEM_PREFERRED_RNG)))
            t = static_cast<uint32_t> (nowMs() * 2654435761u) ^ static_cast<uint32_t> (GetCurrentProcessId());
#else
#if defined(__linux__)
        // Two instances made in the same millisecond in one host must not share a token.
        if (getrandom (&t, sizeof (t), GRND_NONBLOCK) == static_cast<ssize_t> (sizeof (t)))
            continue;
#endif
        t = static_cast<uint32_t> (nowMs() * 2654435761u) ^ static_cast<uint32_t> (getpid());
#endif
    }
    return t;
}

// Writes "<prefix><uid>" into `out` (NUL-terminated). Returns false if it does not fit (it always fits a uint32 uid).
inline bool segmentName (char (&out)[kMaxSegmentName + 1], const char* prefix, uint32_t value) noexcept
{
    char digits[10];
    int n = 0;
    do
    {
        digits[n++] = static_cast<char> ('0' + value % 10);
        value /= 10;
    } while (value != 0);

    const size_t prefixLen = std::strlen (prefix);
    if (prefixLen + static_cast<size_t> (n) > kMaxSegmentName)
        return false;
    std::memcpy (out, prefix, prefixLen);
    for (int i = 0; i < n; ++i)
        out[prefixLen + static_cast<size_t> (i)] = digits[n - 1 - i];
    out[prefixLen + static_cast<size_t> (n)] = '\0';
    return true;
}

// The production segment of this user: "/valink1.<uid>", or "Local\\valink1" on Windows.
inline bool defaultSegmentName (char (&out)[kMaxSegmentName + 1]) noexcept
{
#if defined(_WIN32)
    std::memcpy (out, kWindowsSegmentName, sizeof (kWindowsSegmentName));
    return true;
#else
    return segmentName (out, kSegmentPrefix, static_cast<uint32_t> (getuid()));
#endif
}

// Tests only (production never removes the segment). Nothing to do on Windows: the mapping goes with its last handle.
inline bool unlinkSegment (const char* name) noexcept
{
#if defined(_WIN32)
    (void) name;
    return true;
#else
    return shm_unlink (name) == 0;
#endif
}

enum class OpenState
{
    closed,      // never opened, or closed
    waiting,     // mapped; another opener is still writing the header (call poll() on later ticks)
    ready,
    unavailable  // shm_open / mmap failed, the header does not match, or it never became ready: no presence in this instance
};

enum class Generation
{
    mailbox,
    harmony,
    pull,    // pazo-link asks for snapshots in live/
    push     // pazo-link's patches are in live/
};

enum class WriteResult
{
    ok,
    busy,        // another writer holds the seqlock (try again next tick)
    lost,        // the slot is no longer ours (it was freed as dead): nothing was written; claim another
    unavailable  // bus not ready or bad slot index
};

enum class ReadResult
{
    changed,     // a consistent copy was made into `out`
    unchanged,   // same sequence as last time: nothing copied
    busy,        // a writer was active in every attempt (read it next tick)
    unavailable
};

// What a reaper remembers between passes, to spot a slot stuck mid-write (odd sequence twice with the heartbeat stopped).
struct ReapMemory
{
    uint32_t owner[kSlots] {};
    uint32_t oddSequence[kSlots] {};   // 0 = the sequence was even (0 is even, so it never matches an odd sequence)
    uint64_t heartbeat[kSlots] {};
};

// A sequence value no reader has seen: odd, and an accepted read is always even.
inline constexpr uint32_t kNeverSeen = 0xffffffffu;

// --- The bus ----------------------------------------------------------------------------------------------------------------

class Bus
{
public:
    Bus() = default;
    ~Bus() { close(); }
    Bus (const Bus&) = delete;
    Bus& operator= (const Bus&) = delete;

    // Maps the segment (creating and sizing it if it is new) and tries to finish its header. Never spins: if another opener is
    // writing the header, the state is `waiting` and poll() on later ticks resolves it (ready, or unavailable after kOpenWaitMs).
    // Message thread only (system calls).
    OpenState open (const char* name, int64_t now) noexcept
    {
        close();
        if (std::strlen (name) > kMaxSegmentName)
            return state_ = OpenState::unavailable;
#if defined(_WIN32)
        // Fresh pages are zero, as in POSIX; an existing smaller mapping fails MapViewOfFile.
        const HANDLE mapping = CreateFileMappingA (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                                   static_cast<DWORD> (kSegmentBytes), name);
        if (mapping == nullptr)
            return state_ = OpenState::unavailable;
        void* p = MapViewOfFile (mapping, FILE_MAP_ALL_ACCESS, 0, 0, kSegmentBytes);
        if (p == nullptr)
        {
            CloseHandle (mapping);
            return state_ = OpenState::unavailable;
        }
        mapping_ = mapping; // the name lasts while a handle is open: keep it with the view
#else
        const int fd = shm_open (name, O_CREAT | O_RDWR, 0600);
        if (fd < 0)
            return state_ = OpenState::unavailable;

        struct stat st {};
        if (fstat (fd, &st) != 0)
            return fail (fd);
        if (st.st_size == 0)
        {
            // On macOS only the first ftruncate of a shm object succeeds; a loser gets EINVAL and the size the winner set.
            if (ftruncate (fd, static_cast<off_t> (kSegmentBytes)) != 0 && errno != EINVAL)
                return fail (fd);
            if (fstat (fd, &st) != 0)
                return fail (fd);
        }
        if (st.st_size < static_cast<off_t> (kSegmentBytes))
            return fail (fd);

        void* p = mmap (nullptr, kSegmentBytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close (fd);
        if (p == MAP_FAILED)
            return state_ = OpenState::unavailable;
#endif

        segment_ = static_cast<Segment*> (p);
        Header& h = segment_->header;
        uint32_t blank = 0;
        if (h.initState.compare_exchange_strong (blank, 1, std::memory_order_acq_rel, std::memory_order_acquire))
        {
            h.magic.store (kMagic, std::memory_order_relaxed);
            h.version.store (kLayoutVersion, std::memory_order_relaxed);
            h.slotCount.store (static_cast<uint32_t> (kSlots), std::memory_order_relaxed);
            h.slotBytes.store (static_cast<uint32_t> (kSlotBytes), std::memory_order_relaxed);
            h.initState.store (2, std::memory_order_release);
        }
        openDeadline_ = now + kOpenWaitMs;
        state_ = OpenState::waiting;
        return poll (now);
    }

    // While `waiting`: ready once the header is published and matches; unavailable if it does not match or after kOpenWaitMs.
    OpenState poll (int64_t now) noexcept
    {
        if (state_ != OpenState::waiting)
            return state_;
        const Header& h = segment_->header;
        if (h.initState.load (std::memory_order_acquire) == 2)
        {
            const bool matches = h.magic.load (std::memory_order_relaxed) == kMagic
                              && h.version.load (std::memory_order_relaxed) == kLayoutVersion
                              && h.slotCount.load (std::memory_order_relaxed) == static_cast<uint32_t> (kSlots)
                              && h.slotBytes.load (std::memory_order_relaxed) == static_cast<uint32_t> (kSlotBytes);
            if (matches)
                return state_ = OpenState::ready;
            unmap();
            return state_ = OpenState::unavailable;
        }
        if (now >= openDeadline_)
        {
            unmap();
            return state_ = OpenState::unavailable;
        }
        return state_;
    }

    // Unmaps. Never shm_unlink (see the top of the file). Does not release a slot: call vacate() first.
    void close() noexcept
    {
        unmap();
        state_ = OpenState::closed;
    }

    OpenState state() const noexcept { return state_; }
    bool ready() const noexcept { return state_ == OpenState::ready; }

    // --- Generations (two memory operations, no system call) ---

    uint64_t generation (Generation g) const noexcept
    {
        return ready() ? counter (g).load (std::memory_order_acquire) : 0;
    }

    // Call after the file's rename (for pull and push: when the request or the patches are ready). Returns false without a bus.
    bool bump (Generation g) noexcept
    {
        if (! ready())
            return false;
        counter (g).fetch_add (1, std::memory_order_release);
        return true;
    }

    // For a writer: lets a bus that is still `waiting` finish opening (a cheap load, no spinning) and then bumps. Call it after the
    // file's rename. Returns false when there is no bus (the readers then rely on their fallback).
    bool announce (Generation g, int64_t now) noexcept
    {
        poll (now);
        return bump (g);
    }

    // --- Slots ---

    // Takes the first free slot (compare_exchange of the owner token 0 -> token), stamps the heartbeat and publishes `initial`.
    // Returns the slot index, or -1 if every free slot is taken or being written (stay without presence and try again later).
    // The seqlock is held from before the token is set until the content is written, so a slot that shows an owner never shows
    // another presence: neither an empty one nor the one of a dead owner that a reaper freed.
    int claim (uint32_t token, int64_t now, const Presence& initial) noexcept
    {
        if (! ready() || token == 0)
            return -1;
        for (int i = 0; i < kSlots; ++i)
        {
            Slot& s = segment_->slots[i];
            uint32_t seq = 0;
            if (s.owner.load (std::memory_order_relaxed) != 0 || ! lock (s, seq))
                continue;
            // Stamp first, so a reaper that sees our token (acquire) also sees a fresh heartbeat, never a dead owner's.
            s.heartbeat.store (static_cast<uint64_t> (now), std::memory_order_relaxed);
            uint32_t freeToken = 0;
            const bool taken = s.owner.compare_exchange_strong (freeToken, token, std::memory_order_acq_rel, std::memory_order_relaxed);
            if (taken)
            {
                s.heartbeat.store (static_cast<uint64_t> (now), std::memory_order_release);
                write (s, initial);
            }
            s.sequence.store (seq + 2, std::memory_order_release);
            if (taken)
                return i;
        }
        return -1;
    }

    // Seqlock write. The sequence goes even s -> odd s+1 by compare_exchange (so it is also the lock between writers), the owner
    // token is checked (not ours: back to s+2 without touching the content), then the words are written and s+2 is published.
    WriteResult publish (int slot, uint32_t token, const Presence& p) noexcept
    {
        if (! ready() || slot < 0 || slot >= kSlots)
            return WriteResult::unavailable;
        Slot& s = segment_->slots[slot];

        uint32_t seq = 0;
        if (! lock (s, seq))
            return WriteResult::busy;

        const bool ours = s.owner.load (std::memory_order_acquire) == token;
        if (ours)
            write (s, p);
        s.sequence.store (seq + 2, std::memory_order_release);
        return ours ? WriteResult::ok : WriteResult::lost;
    }

    // The owner refreshes its heartbeat (every kHeartbeatMs). Returns false if the slot is no longer ours.
    bool beat (int slot, uint32_t token, int64_t now) noexcept
    {
        if (! ready() || slot < 0 || slot >= kSlots)
            return false;
        Slot& s = segment_->slots[slot];
        if (s.owner.load (std::memory_order_acquire) != token)
            return false;
        s.heartbeat.store (static_cast<uint64_t> (now), std::memory_order_release);
        return true;
    }

    // Empties the slot and releases it (owner token -> 0). Returns false if it was not ours.
    bool vacate (int slot, uint32_t token) noexcept
    {
        if (! ready() || slot < 0 || slot >= kSlots)
            return false;
        Presence empty;
        std::memset (&empty, 0, sizeof (empty));
        publish (slot, token, empty);
        uint32_t mine = token;
        return segment_->slots[slot].owner.compare_exchange_strong (mine, 0, std::memory_order_acq_rel, std::memory_order_relaxed);
    }

    uint32_t ownerOf (int slot) const noexcept
    {
        return ready() && slot >= 0 && slot < kSlots ? segment_->slots[slot].owner.load (std::memory_order_acquire) : 0;
    }

    uint64_t heartbeatOf (int slot) const noexcept
    {
        return ready() && slot >= 0 && slot < kSlots ? segment_->slots[slot].heartbeat.load (std::memory_order_acquire) : 0;
    }

    // Seqlock read: s1 = sequence (acquire), odd -> retry; copy the words; acquire fence; s2 = sequence; valid if s1 == s2.
    // At most kReadAttempts tries. `lastSeen` (start with kNeverSeen) skips the copy when the content has not changed.
    ReadResult read (int slot, uint32_t& lastSeen, Presence& out) const noexcept
    {
        if (! ready() || slot < 0 || slot >= kSlots)
            return ReadResult::unavailable;
        const Slot& s = segment_->slots[slot];
        auto* bytes = reinterpret_cast<unsigned char*> (&out);

        for (int attempt = 0; attempt < kReadAttempts; ++attempt)
        {
            const uint32_t s1 = s.sequence.load (std::memory_order_acquire);
            if ((s1 & 1u) != 0)
                continue;
            if (s1 == lastSeen)
                return ReadResult::unchanged;
            for (size_t w = 0; w < kPresenceWords; ++w)
            {
                const uint64_t word = s.words[w].load (std::memory_order_relaxed);
                std::memcpy (bytes + w * sizeof (uint64_t), &word, sizeof (word));
            }
            std::atomic_thread_fence (std::memory_order_acquire);
            if (s.sequence.load (std::memory_order_relaxed) == s1)
            {
                lastSeen = s1;
                return ReadResult::changed;
            }
        }
        return ReadResult::busy;
    }

    // Frees dead slots: heartbeat older than kDeadMs, or an odd sequence in two passes in a row with the heartbeat stopped (an
    // owner that died mid-write). Frees by compare_exchange of the token it saw, so of two reapers one wins; a freed slot left
    // mid-write gets its sequence back to even, and so does a free one whose claimer died. Returns how many owners it freed.
    int reap (int64_t now, ReapMemory& memory) noexcept
    {
        if (! ready())
            return 0;
        int freed = 0;
        for (int i = 0; i < kSlots; ++i)
        {
            Slot& s = segment_->slots[i];
            uint32_t owner = s.owner.load (std::memory_order_acquire);
            if (owner == 0)
            {
                // A claimer that died between taking the seqlock and taking the slot leaves it free with an odd sequence, which
                // claim() skips. Seen twice with a dead heartbeat, it goes back to even.
                uint32_t seq = s.sequence.load (std::memory_order_acquire);
                const bool odd = (seq & 1u) != 0;
                if (odd && memory.owner[i] == 0 && memory.oddSequence[i] == seq
                    && ageMs (s.heartbeat.load (std::memory_order_acquire), now) > kDeadMs)
                    s.sequence.compare_exchange_strong (seq, seq + 1, std::memory_order_release, std::memory_order_relaxed);
                memory.owner[i] = 0;
                memory.oddSequence[i] = odd ? seq : 0;
                memory.heartbeat[i] = 0;
                continue;
            }
            const uint64_t heartbeat = s.heartbeat.load (std::memory_order_acquire);
            const uint32_t seq = s.sequence.load (std::memory_order_acquire);
            const bool odd = (seq & 1u) != 0;
            const bool stale = ageMs (heartbeat, now) > kDeadMs;
            const bool stuck = odd && memory.owner[i] == owner && memory.oddSequence[i] == seq && memory.heartbeat[i] == heartbeat;

            memory.owner[i] = owner;
            memory.oddSequence[i] = odd ? seq : 0;
            memory.heartbeat[i] = heartbeat;

            if (! (stale || stuck))
                continue;
            if (s.owner.compare_exchange_strong (owner, 0, std::memory_order_acq_rel, std::memory_order_relaxed))
            {
                ++freed;
                if (odd)
                {
                    uint32_t expected = seq;
                    s.sequence.compare_exchange_strong (expected, seq + 1, std::memory_order_release, std::memory_order_relaxed);
                }
                memory.owner[i] = 0;
                memory.oddSequence[i] = 0;
                memory.heartbeat[i] = 0;
            }
        }
        return freed;
    }

    // Raw access to the shared layout, for tests and diagnostics only (e.g. to simulate an owner that died mid-write).
    Segment* segmentForTesting() const noexcept { return segment_; }

private:
    // Takes the seqlock of a slot (even -> odd) without waiting; `seq` is the even value it had.
    static bool lock (Slot& s, uint32_t& seq) noexcept
    {
        seq = s.sequence.load (std::memory_order_relaxed);
        return (seq & 1u) == 0
               && s.sequence.compare_exchange_strong (seq, seq + 1, std::memory_order_acquire, std::memory_order_relaxed);
    }

    // The content of a slot whose seqlock the caller holds.
    static void write (Slot& s, const Presence& p) noexcept
    {
        std::atomic_thread_fence (std::memory_order_release);
        const auto* bytes = reinterpret_cast<const unsigned char*> (&p);
        for (size_t w = 0; w < kPresenceWords; ++w)
        {
            uint64_t word;
            std::memcpy (&word, bytes + w * sizeof (uint64_t), sizeof (word));
            s.words[w].store (word, std::memory_order_relaxed);
        }
    }

    std::atomic<uint64_t>& counter (Generation g) const noexcept
    {
        Header& h = segment_->header;
        switch (g)
        {
            case Generation::mailbox: return h.mailboxGeneration;
            case Generation::harmony: return h.harmonyGeneration;
            case Generation::pull:    return h.pullGeneration;
            case Generation::push:    break;
        }
        return h.pushGeneration;
    }

#if ! defined(_WIN32)
    OpenState fail (int fd) noexcept
    {
        ::close (fd);
        return state_ = OpenState::unavailable;
    }
#endif

    void unmap() noexcept
    {
#if defined(_WIN32)
        if (segment_ != nullptr)
            UnmapViewOfFile (segment_);
        if (mapping_ != nullptr)
            CloseHandle (mapping_);
        mapping_ = nullptr;
#else
        if (segment_ != nullptr)
            munmap (segment_, kSegmentBytes);
#endif
        segment_ = nullptr;
    }

#if defined(_WIN32)
    HANDLE mapping_ = nullptr;
#endif
    Segment* segment_ = nullptr;
    OpenState state_ = OpenState::closed;
    int64_t openDeadline_ = 0;
};

// What a reader remembers of one generation counter: it reads the file the counter stands for only when it changed.
// For pull and push there is no file to fall back on: only `changed` is a request.
// Two memory loads per tick, no system call. `noBus` tells the caller to use its fallback check (the file's date and size) this
// tick: there is no bus, or the bus just became ready and this look only records the counter (so a change from before is not lost).
class GenerationWatch
{
public:
    enum class Poll
    {
        noBus,
        unchanged,
        changed
    };

    Poll poll (const Bus& bus, Generation g) noexcept
    {
        if (! bus.ready())
        {
            known_ = false;
            return Poll::noBus;
        }
        const uint64_t now = bus.generation (g);
        if (! known_)
        {
            seen_ = now;
            known_ = true;
            return Poll::noBus;
        }
        if (now == seen_)
            return Poll::unchanged;
        seen_ = now;
        return Poll::changed;
    }

    // What is there now counts as seen (a new instance, or a state just loaded). Call it BEFORE reading the file: a write that
    // lands in between then shows as a change and is read again, never missed.
    void rebase (const Bus& bus, Generation g) noexcept
    {
        known_ = bus.ready();
        seen_ = known_ ? bus.generation (g) : 0;
    }

    bool known() const noexcept { return known_; }

private:
    uint64_t seen_ = 0;
    bool known_ = false;
};
} // namespace linkbus
