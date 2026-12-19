#ifndef SPLIT_CORE_CLIENT_HPP_
#define SPLIT_CORE_CLIENT_HPP_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/evaluator.hpp"
#include "core/input.hpp"
#include "core/validation.hpp"

namespace split::core {

// Pure client facade, ported from `client.rs`. Given the SDK state, a read-only view of the
// stored data and a call, it returns the result, the log entries and the impressions to record.
// The networked SDK wraps it with I/O.

inline constexpr const char* kDestroyedMessage = "Client has already been destroyed - no calls possible";
inline constexpr const char* kNotReadyMessage = "Client is not ready - no calls possible";

enum class SdkState { kReady, kNotReady, kDestroyed };

// Storage queries the client needs besides evaluation data.
class ClientData : public EvaluationData {
public:
    // Names of the flags that belong to any of `flag_sets`.
    virtual std::vector<std::string> FlagNamesBySets(const std::vector<std::string>& flag_sets) const = 0;
    // Whether at least one stored flag uses this traffic type.
    virtual bool TrafficTypeExists(std::string_view traffic_type) const = 0;
    // Called once per call, after input validation, with the matching key (nullopt for the
    // manager) and the flags about to be read.
    virtual void Prefetch(std::optional<std::string_view> key, const std::vector<std::string>& flags) const;
};

// Public evaluation methods; `name()` is the prefix used in log messages.
enum class Method {
    kTreatment,
    kTreatmentWithConfig,
    kTreatments,
    kTreatmentsWithConfig,
    kTreatmentsByFlagSet,
    kTreatmentsByFlagSets,
    kTreatmentsWithConfigByFlagSet,
    kTreatmentsWithConfigByFlagSets,
};

const char* MethodName(Method method) noexcept;

struct TreatmentWithConfig {
    std::string treatment;
    std::optional<std::string> config;
};

// An impression plus whether its flag has impressions disabled.
struct Impression {
    std::string key_name;
    std::string feature;
    std::string treatment;
    std::optional<std::string> label;
    std::optional<std::int64_t> change_number;
    std::optional<std::string> bucketing_key;
    std::int64_t time = 0;
    // Set by the dedupe observer to the time this impression was last seen. Not part of the wire form.
    std::optional<std::int64_t> previous_time;
    std::optional<std::string> properties;
};

struct DecoratedImpression {
    Impression impression;
    bool disabled = false;
};

// Result of one public call.
template <typename T>
struct Outcome {
    T result;
    Logs logs;
    std::vector<DecoratedImpression> impressions;
    // An evaluation threw; it is logged in `logs`, and the SDK counts it once per call in telemetry.
    bool exception = false;
};

struct Event {
    std::string key;
    std::string traffic_type_name;
    std::string event_type_id;
    std::optional<Json> value;
    std::int64_t timestamp = 0;
    std::optional<Json> properties;
    // Estimated size in bytes, used for queue limits.
    std::size_t size = 0;
};

struct ClientOptions {
    bool labels_enabled = true;
    // Localhost mode skips the traffic type existence check in `track`.
    bool localhost = false;
    AttributeRules attribute_rules = AttributeRules::kServer;
    // The configured flag sets filter (Config::set_flag_sets_filter), or null/empty for none. A by-flag-set call
    // that names a set outside it warns and ignores that set, since the SDK never syncs its flags.
    std::shared_ptr<const std::vector<std::string>> flag_sets_filter;
};

using Treatments = std::vector<std::pair<std::string, TreatmentWithConfig>>;

// One call's view of the SDK: state, data, evaluator, options and the current time.
class Client {
public:
    Client(SdkState state, const ClientData& data, const Evaluator& evaluator, ClientOptions options,
           std::int64_t now_ms);

    // `GetTreatment` and `GetTreatmentWithConfig`.
    Outcome<TreatmentWithConfig> GetTreatment(Method method, const Input& key, const Input& flag,
                                              const Input& attributes, const Input* properties = nullptr) const;

    // Same as `GetTreatment`, returning the label, change number and error kind. A destroyed
    // client reports `EvaluationError::kNotReady`.
    Outcome<EvaluationResult> GetTreatmentDetails(Method method, const Input& key, const Input& flag,
                                                  const Input& attributes, const Input* properties = nullptr) const;

    // `GetTreatments` and `GetTreatmentsWithConfig`. Results follow the validated flag order.
    Outcome<Treatments> GetTreatments(Method method, const Input& key, const Input& flags, const Input& attributes,
                                      const Input* properties = nullptr) const;

    // `GetTreatments*_by_flag_sets`: evaluates every flag in any of the given sets.
    Outcome<Treatments> GetTreatmentsByFlagSets(Method method, const Input& key, const Input& flag_sets,
                                                const Input& attributes, const Input* properties = nullptr) const;

    // `GetTreatments*_by_flag_set`: a single flag set.
    Outcome<Treatments> GetTreatmentsByFlagSet(Method method, const Input& key, const Input& flag_set,
                                               const Input& attributes, const Input* properties = nullptr) const;

    // `track`. Returns the event to queue, or nullopt when the input is invalid.
    Outcome<std::optional<Event>> Track(const Input& key, const Input& traffic_type, const Input& event_type,
                                        const Input& value, const Input& properties) const;

    // `manager.split`: the stored flag, or nullptr.
    Outcome<const Flag*> ManagerSplit(const Input& flag) const;

private:
    TreatmentWithConfig Fallback(std::string_view flag) const;
    EvaluationResult Unevaluated(std::string_view flag, EvaluationError error) const;
    Treatments Fallbacks(std::vector<std::string> names) const;
    // Validated evaluation-option properties as JSON, or nullopt.
    std::optional<std::string> OptionsProperties(Logs& logs, const Input* properties, const std::string& op) const;
    std::optional<DecoratedImpression> impression(std::string_view key, const std::optional<std::string>& bucketing,
                                                  std::string_view flag, const EvaluationResult& result,
                                                  const std::optional<std::string>& properties) const;
    EvaluationResult Evaluate(std::string_view key, const std::optional<std::string>& bucketing, std::string_view flag,
                              const Json* attributes) const;
    // Logs the destroyed / not-ready errors. Returns false when the client is destroyed.
    bool CheckUsable(Logs& logs) const;
    // Marks `out` and logs the cause when `result` is an evaluation that threw.
    template <typename T>
    static void ReportException(Outcome<T>& out, const std::string& op, const std::string& flag,
                                const EvaluationResult& result);

    SdkState state_;
    const ClientData& data_;
    const Evaluator& evaluator_;
    ClientOptions options_;
    std::int64_t now_ms_;
};

}  // namespace split::core

#endif
