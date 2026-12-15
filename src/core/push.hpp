#ifndef SPLIT_CORE_PUSH_HPP_
#define SPLIT_CORE_PUSH_HPP_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

#include "core/error.hpp"
#include "core/json.hpp"

namespace split::core {

// Streaming notification parsing, payload decoding and the push status state machine, ported
// from `push.rs` (Python `push/parser.py`, `push/workers.py`, `push/status_tracker.py`).
// Parsing failures throw ParseError.

inline constexpr const char* kSseEventMessage = "message";
inline constexpr const char* kSseEventError = "error";
inline constexpr const char* kOccupancyPrefix = "[?occupancy=metrics.publishers]";
// Largest decompressed instant-update payload. Rust and Python have no cap.
inline constexpr std::size_t kMaxPayloadBytes = 16 * 1024 * 1024;
// Allows base64-encoded payloads while bounding unterminated multiline events.
inline constexpr std::size_t kMaxSseEventBytes = 32 * 1024 * 1024;

enum class ControlType { kStreamingEnabled, kStreamingPaused, kStreamingDisabled };
// STREAMING_RESUMED is accepted as STREAMING_ENABLED.
std::optional<ControlType> ParseControlType(std::string_view raw);
const char* ControlTypeName(ControlType type) noexcept;

enum class Compression { kNone, kGzip, kZlib };
std::optional<Compression> CompressionFromCode(std::int64_t code);

// Base64 (standard alphabet, padding required) or base64url without padding. Throws ParseError.
std::string Base64Decode(std::string_view text, bool url_safe_no_pad);

// Decodes a base64 payload compressed as announced, then parses it as JSON.
Json DecodePayload(std::string_view data, Compression compression);

// SPLIT_UPDATE or RB_SEGMENT_UPDATE, with its optional inline definition.
struct DefinitionUpdate {
    std::string channel;
    std::optional<std::int64_t> timestamp;
    std::int64_t change_number = 0;
    std::optional<std::int64_t> previous_change_number;
    std::optional<std::string> definition;
    std::optional<std::int64_t> compression;

    // The inline definition, or nullopt when the notification carries none.
    std::optional<Json> DecodeDefinition() const;
    // A payload is present and its previous change number equals storage.
    bool IsInstantUpdate(std::optional<std::int64_t> storage_change_number) const;
};

struct AblyError {
    std::optional<std::int64_t> code;
    std::optional<std::int64_t> status_code;
    std::optional<std::string> message;
    std::optional<std::string> href;

    // Outside 40000-49999.
    bool ShouldBeIgnored() const noexcept;
    // Token expiry (40140-40149).
    bool IsRetryable() const noexcept;
};

struct SplitUpdate {
    DefinitionUpdate update;
};
struct RuleBasedSegmentUpdate {
    DefinitionUpdate update;
};
struct SplitKill {
    std::string channel;
    std::optional<std::int64_t> timestamp;
    std::int64_t change_number = 0;
    std::string split_name;
    std::string default_treatment;
};
struct SegmentUpdate {
    std::string channel;
    std::optional<std::int64_t> timestamp;
    std::optional<std::int64_t> change_number;
    std::string segment_name;
};
struct Occupancy {
    std::string channel;
    std::optional<std::int64_t> timestamp;
    std::int64_t publishers = 0;
};
struct Control {
    std::string channel;
    std::optional<std::int64_t> timestamp;
    ControlType control_type = ControlType::kStreamingEnabled;
};

// Client-side (device mode) notification: the memberships of some keys changed. `large` selects
// the namespace (MEMBERSHIPS_LS_UPDATE). `strategy` says how to react (see MembershipStrategy).
enum class MembershipStrategy { kUnboundedFetch = 0, kBoundedFetch = 1, kKeyList = 2, kSegmentRemoval = 3 };
struct MembershipUpdate {
    std::string channel;
    std::optional<std::int64_t> timestamp;
    bool large = false;
    std::int64_t change_number = 0;
    // Segment names: the one added or removed (KeyList), those removed (SegmentRemoval).
    std::vector<std::string> names;
    std::optional<std::int64_t> compression;
    std::optional<std::string> data;
    // Raw `u`; an unknown value is treated as UnboundedFetch.
    std::int64_t strategy = 0;
    // Spread of the fetch over time: `i` interval in ms, `h` hash function (0 = no delay), `s` seed.
    std::optional<std::int64_t> interval_ms;
    std::optional<std::int64_t> hash_function;
    std::optional<std::int64_t> seed;

    MembershipStrategy kind() const noexcept;
};

using Notification = std::variant<SplitUpdate, RuleBasedSegmentUpdate, SplitKill, SegmentUpdate, MembershipUpdate,
                                  Occupancy, Control, AblyError>;

// Hash of a matching key used by membership notifications: the first 64 bits of MurmurHash3
// x64 128 over the UTF-8 key, seed 0.
std::uint64_t MembershipKeyHash(std::string_view key) noexcept;

// BoundedFetchRequest: `data` is a compressed bitmap; a key is selected when the bit at
// (low 32 bits of its hash) mod (bitmap bits) is set. An empty bitmap selects nothing.
std::string DecodeBitmap(std::string_view data, Compression compression);
bool BitmapContains(const std::string& bitmap, std::uint64_t key_hash) noexcept;

// KeyList: `data` is a compressed JSON object {"a": [...], "r": [...]} of key hashes written as
// decimal numbers or strings. Throws ParseError.
struct KeyList {
    std::set<std::uint64_t> added;
    std::set<std::uint64_t> removed;
};
KeyList DecodeKeyList(std::string_view data, Compression compression);

// Time to wait before fetching, so that clients spread out: 0 when `h` is 0, else
// murmur3_32(key, seed) mod interval (60 s when the interval is missing or 0).
std::chrono::milliseconds MembershipDelay(const MembershipUpdate& update, std::string_view key) noexcept;

// Parses one SSE event. nullopt for messages without `data` or `channel`, which are ignored.
std::optional<Notification> ParseIncomingEvent(std::string_view event, std::string_view data);

// Streaming auth token (`models/token.py`).
struct Token {
    bool push_enabled = false;
    std::string token;
    // Channel name to capabilities, from the JWT `x-ably-capability` claim.
    std::map<std::string, std::vector<std::string>> channels;
    std::int64_t exp = 0;
    std::int64_t iat = 0;

    // A response without pushEnabled and token, with push disabled, or with a token that is
    // not a JWT yields a disabled token.
    static Token FromAuthResponse(std::string_view body);
    std::int64_t RefreshInSecs(std::int64_t grace_secs) const noexcept;
    // Subscribe-only channels, then the occupancy channels of those carrying
    // channel-metadata:publishers.
    std::string ChannelsParam() const;
};

struct SseEvent {
    std::optional<std::string> id;
    std::optional<std::string> event;
    std::optional<std::string> retry;
    std::optional<std::string> data;
};

// Incremental text/event-stream decoder: feed lines, get an event on each blank line.
class SseDecoder {
public:
    // One line without its terminator.
    std::optional<SseEvent> PushLine(std::string_view line);

private:
    SseEvent current_;
    bool has_fields_ = false;
    std::size_t event_bytes_ = 0;
};

enum class PushStatus { kUp, kDown, kRetryableError, kNonRetryableError };

// Python's PushStatusTracker.
class PushStatusTracker {
public:
    PushStatusTracker() { Reset(); }
    void Reset();
    void NotifySseShutdownExpected() noexcept { shutdown_expected_ = true; }
    PushStatus last_status() const noexcept { return last_status_; }

    std::optional<PushStatus> HandleOccupancy(const std::string& channel, std::int64_t timestamp,
                                              std::int64_t publishers);
    std::optional<PushStatus> HandleControl(ControlType type, std::int64_t timestamp);
    std::optional<PushStatus> HandleAblyError(const AblyError& error);
    // Unrequested disconnects are retryable; requested ones produce no status.
    std::optional<PushStatus> HandleDisconnect();

private:
    std::optional<PushStatus> Propagate(PushStatus status);
    bool OccupancyOk() const;
    std::optional<PushStatus> UpdateStatus();

    std::unordered_map<std::string, std::int64_t> publishers_;
    ControlType last_control_ = ControlType::kStreamingEnabled;
    PushStatus last_status_ = PushStatus::kUp;
    std::int64_t control_ts_ = -1;
    std::int64_t occupancy_ts_ = -1;
    bool shutdown_expected_ = false;
};

}  // namespace split::core

#endif
