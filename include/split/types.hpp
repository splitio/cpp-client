#ifndef SPLIT_TYPES_HPP_
#define SPLIT_TYPES_HPP_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace split {

// A value in evaluation attributes or in event and impression properties. Lists hold strings,
// as the set matchers expect. Datetimes are passed as milliseconds since the epoch.
//
// Numeric and date rules read attributes as the JavaScript browser SDK does: any number, whole or
// decimal, is compared as a number, and a datetime is in milliseconds, the unit of the rule's own
// date. A string is read as a number only when it is made of digits.
using Value = std::variant<std::nullptr_t, bool, std::int64_t, double, std::string, std::vector<std::string>>;

// Evaluation attributes, matched by targeting rules.
using Attributes = std::map<std::string, Value>;
// Event and impression properties.
using Properties = std::map<std::string, Value>;

// The key to evaluate: a matching key and an optional bucketing key. A plain string is a
// matching key that is also used for bucketing.
struct Key {
    std::string matching_key;
    std::optional<std::string> bucketing_key;

    Key(std::string matching) : matching_key(std::move(matching)) {}  // NOLINT: implicit on purpose
    Key(const char* matching) : matching_key(matching) {}             // NOLINT: implicit on purpose
    Key(std::string matching, std::string bucketing)
        : matching_key(std::move(matching)), bucketing_key(std::move(bucketing)) {}
};

// Per-call options (Python `evaluation_options`).
struct EvaluationOptions {
    // Attached to the impressions of this call.
    std::optional<Properties> properties;
};

// A treatment and the configuration attached to it, if any.
struct TreatmentWithConfig {
    std::string treatment;
    // Configuration of the treatment, a JSON string, if any.
    std::optional<std::string> config;

    friend bool operator==(const TreatmentWithConfig& a, const TreatmentWithConfig& b) {
        return a.treatment == b.treatment && a.config == b.config;
    }
};

// Why an evaluation returned control (or its fallback) instead of a computed treatment.
enum class EvaluationError { kNotReady, kFlagNotFound, kInvalidInput, kException };

// Treatment plus why it was chosen.
struct TreatmentDetails {
    std::string treatment;
    std::optional<std::string> config;
    // Rule that matched, e.g. "default rule", "killed", "not ready". Empty when the call stopped
    // before evaluating.
    std::optional<std::string> label;
    std::optional<std::int64_t> change_number;
    // Set for the errors listed above. An existing flag can evaluate to control (or its
    // configured fallback) without setting an error, e.g. for an unsupported matcher.
    std::optional<EvaluationError> error;
};

// A flag that must evaluate to one of `treatments` before the flag that lists it can match.
struct Prerequisite {
    std::string flag;
    std::vector<std::string> treatments;
};

// A flag as the manager shows it (Python `SplitView`).
struct SplitView {
    std::string name;
    std::string traffic_type;
    bool killed = false;
    // Every treatment the targeting rules can return, sorted.
    std::vector<std::string> treatments;
    std::int64_t change_number = 0;
    // Configuration per treatment (JSON strings); treatments without one are omitted.
    std::map<std::string, std::string> configs;
    std::string default_treatment;
    // Flag sets, sorted.
    std::vector<std::string> sets;
    bool impressions_disabled = false;
    std::vector<Prerequisite> prerequisites;
};

// Whether impressions and events may be sent to Harness. Granted (the default) sends them.
// Declined records nothing and discards what is queued. Unknown records them in the bounded
// queues and sends nothing until consent becomes Granted (or discards them on Declined). The
// impression listener hears every impression while Granted or Unknown; while Declined it hears none.
// The status can go from Unknown to Granted or Declined, and between those two, but never back
// to Unknown: SetUserConsent(kUnknown) on a Granted or Declined factory logs a warning and keeps the
// status. Config::set_user_consent may start at Unknown. Telemetry that holds no user data is still sent.
enum class UserConsent { kGranted, kDeclined, kUnknown };

// Public SDK events.
//
// kSdkReadyFromCache fires once, as soon as definitions persisted by an earlier run were loaded
// (device mode with Config::set_device_cache); evaluations then use that possibly stale data. With
// no usable cache it fires together with, and just before, kSdkReady. kSdkReady means the data is
// up to date with Harness; kSdkReadyTimedOut still lets the SDK become ready later.
enum class SdkEvent { kSdkReady, kSdkReadyTimedOut, kSdkUpdate, kSdkReadyFromCache };

// Passed to the kSdkUpdate, kSdkReady and kSdkReadyFromCache handlers.
//
// kSdkUpdate: `type` says what changed and `names` lists the changed flags. A flag (or flag and
// rule-based segment) change is kFlagUpdate with the flag names. A membership, segment or
// rule-based-segment-only change is kSegmentsUpdate with EMPTY `names`: names are flag names only, and
// the SDK cannot tell which flags a segment change touches.
//
// kSdkReady and kSdkReadyFromCache (SDK events spec, "Event metadata keys"): `initial_cache_load` and
// `last_update_timestamp` describe the data this run started from, and are the same for both events of
// one key. With a usable persisted cache (Config::set_device_cache) for that key, `initial_cache_load` is
// false and `last_update_timestamp` is when the cache was last written, in milliseconds since the epoch.
// Without one (a first run, an expired, cleared or foreign cache, or no cache configured)
// `initial_cache_load` is true, `last_update_timestamp` is empty, and kSdkReadyFromCache fires together
// with kSdkReady. Only the first key of a client-side factory is cached; the other keys always report
// true and empty. Localhost and consumer (Redis, storage wrapper) modes report false and empty: their
// definitions do not come from Harness through this process. `type` and `names` mean nothing for these
// two events.
struct EventMetadata {
    enum class Type { kFlagUpdate, kSegmentsUpdate };
    Type type = Type::kFlagUpdate;
    std::set<std::string> names;
    bool initial_cache_load = false;
    // Initializers keep `EventMetadata{type, names}` warning-free for existing callers.
    std::optional<std::int64_t> last_update_timestamp = std::nullopt;
};

// Called on the SDK events thread. `metadata` is set for kSdkUpdate, kSdkReady and kSdkReadyFromCache,
// and null for kSdkReadyTimedOut.
using EventHandler = std::function<void(SdkEvent event, const EventMetadata* metadata)>;

// One recorded evaluation: which key got which treatment for which flag, and why.
struct Impression {
    std::string key_name;
    std::string feature;
    std::string treatment;
    std::optional<std::string> label;
    std::optional<std::int64_t> change_number;
    std::optional<std::string> bucketing_key;
    std::int64_t time = 0;
    std::optional<std::int64_t> previous_time;
    // JSON string of the evaluation-option properties, if any.
    std::optional<std::string> properties;
};

// What the impression listener receives (Python `ImpressionListenerBase._construct_data`).
struct ImpressionData {
    Impression impression;
    std::optional<Attributes> attributes;
    // Machine name, or "NA" when IP addresses are disabled.
    std::string instance_id;
    // "cpp_mt-<version>" (server-side) or "cpp_st-<version>" (client-side).
    std::string sdk_language_version;
};

// Receives every impression produced by an evaluation, on the SDK events thread.
using ImpressionListener = std::function<void(const ImpressionData& data)>;

// Severity of an SDK log line, from the most to the least verbose. As a threshold (Config::set_log_level and the
// SPLIT_LOG_LEVEL environment variable) a level lets through itself and everything more severe; kNone turns
// logging off. A log line never has the level kNone.
enum class LogLevel { kDebug, kInfo, kWarning, kError, kNone };

// One SDK log line, as Config::set_log_handler receives it.
struct LogRecord {
    LogLevel level = LogLevel::kInfo;
    // When the line was written.
    std::chrono::system_clock::time_point time;
    // The part of the SDK that wrote it, such as "sync", "sync:streaming", "sync:submitter", "factory" or
    // "engine". Empty for a line that does not name one.
    std::string component;
    // The stable number of this kind of message, documented in the README's Logging section; 0 for a line that has
    // none. A code keeps its meaning across releases, so alerts can match on it rather than on the text.
    int code = 0;
    // The text, without the timestamp, level or factory prefix that the stderr output adds.
    std::string message;
    // Tells apart the factories of one process: 1 for the first factory created, 2 for the next, and so on.
    std::uint64_t factory_id = 0;
    // The writing thread's operating system id (the TID that top, gdb and /proc show on Linux).
    std::uint64_t thread_id = 0;
};

// Receives the SDK's log lines as text (see Config::set_logger). May be called from SDK background threads, so
// it should be thread safe and quick.
using Logger = std::function<void(LogLevel level, const std::string& message)>;
// Receives the SDK's log lines with their metadata (see Config::set_log_handler). Same threading rules as Logger.
using LogHandler = std::function<void(const LogRecord& record)>;

// Readiness and synchronization health.
// How definitions are being kept current: kIdle before the first sync, kPolling on a timer, kStreaming
// when updates are pushed.
enum class SyncMode { kIdle, kPolling, kStreaming };
// A snapshot of readiness and sync health, from Factory::status().
struct Status {
    bool ready = false;
    // True once definitions persisted by an earlier run were loaded (Config::set_device_cache). The
    // SDK evaluates from them before `ready`.
    bool ready_from_cache = false;
    SyncMode mode = SyncMode::kIdle;
    // Wall-clock ms of the last successful sync of flags and of segments, 0 when never.
    std::int64_t last_flags_sync_ms = 0;
    std::int64_t last_segments_sync_ms = 0;
};

// Why creating, readying or starting the SDK failed. Evaluation methods never throw: they
// return control (or a fallback treatment) instead.
class SdkError : public std::runtime_error {
public:
    // kInvalidSdkKey: the key is empty or malformed. kTimeout: BlockUntilReady ran out of time.
    // kLocalhost: the localhost definitions file could not be read. kStorage: the consumer-mode
    // store (Redis or a StorageWrapper) is misconfigured or unreachable. kStart: any other failure to start,
    // such as an invalid client-side Key, an option the chosen factory cannot use, or a call made after
    // Destroy() or in a forked child.
    enum class Kind { kInvalidSdkKey, kTimeout, kLocalhost, kStorage, kStart };
    SdkError(Kind kind, const std::string& message) : std::runtime_error(message), kind_(kind) {}
    Kind kind() const noexcept { return kind_; }

private:
    Kind kind_;
};

// What a non-throwing creation function (`TryCreate`) returns: the object, or why it could not be
// made. Exactly one of `value` and `error` is set. A host built without exceptions uses these
// instead of the throwing constructors.
//
//     auto created = split::server_side::SplitFactory::TryCreate("YOUR_SDK_KEY");
//     if (!created) { Log(created.error->what()); return; }
//     split::server_side::SplitFactory& factory = *created.value;
//
// `Create` is the variant that never throws and never returns an error: it logs it and returns a
// factory that does nothing.
using Treatments = std::map<std::string, std::string>;
using TreatmentsWithConfig = std::map<std::string, TreatmentWithConfig>;

template <typename T>
struct CreateResult {
    std::optional<T> value;
    std::optional<SdkError> error;

    bool ok() const noexcept { return value.has_value(); }
    explicit operator bool() const noexcept { return ok(); }
};

}  // namespace split

#endif
