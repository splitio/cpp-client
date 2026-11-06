#include "split/client.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

#include "core/hash.hpp"
#include "core/json.hpp"
#include "runtime/fork.hpp"
#include "sdk/try_create.hpp"

namespace split::client {

namespace fs = std::filesystem;

namespace {

core::Json ValueToJson(const Value& value) {
    struct V {
        core::Json operator()(std::nullptr_t) const { return nullptr; }
        core::Json operator()(bool v) const { return v; }
        core::Json operator()(std::int64_t v) const { return v; }
        core::Json operator()(double v) const { return v; }
        core::Json operator()(const std::string& v) const { return v; }
        core::Json operator()(const std::vector<std::string>& v) const { return v; }
    };
    return std::visit(V{}, value);
}

std::optional<Value> JsonToValue(const core::Json& j) {
    if (j.is_null()) return Value{nullptr};
    if (j.is_boolean()) return Value{j.get<bool>()};
    if (j.is_number_integer()) return Value{j.get<std::int64_t>()};
    if (j.is_number_float()) return Value{j.get<double>()};
    if (j.is_string()) return Value{j.get<std::string>()};
    if (j.is_array()) {
        std::vector<std::string> list;
        for (const auto& item : j) {
            if (!item.is_string()) return std::nullopt;
            list.push_back(item.get<std::string>());
        }
        return Value{std::move(list)};
    }
    return std::nullopt;
}

std::string Hex16(std::uint64_t v) {
    char buffer[17];
    std::snprintf(buffer, sizeof buffer, "%016llx", static_cast<unsigned long long>(v));
    return buffer;
}

}  // namespace

struct Client::State {
    State(const std::string& sdk_key, const std::string& matching, const split::Config& config, const Options& opts)
        : matching_key(matching), options(opts), factory(sdk_key, matching, config), client(factory.client()) {
        key = options.bucketing_key ? Key(matching_key, *options.bucketing_key) : Key(matching_key);
        if (options.persistent_attributes) {
            if (!config.device_cache || config.device_cache->directory.empty()) {
                throw SdkError(SdkError::Kind::kStart,
                               "client: persistent_attributes needs Config::device_cache.directory");
            }
            std::string prefix;
            for (const char c : config.device_cache->prefix) {
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                    c == '-') {
                    prefix.push_back(c);
                }
            }
            path = (fs::path(config.device_cache->directory) /
                    ((prefix.empty() ? "" : prefix + "-") + "split-attributes-" +
                     Hex16(core::Murmur3128X64(sdk_key + '\0' + matching_key, 0)) + ".json"))
                       .string();
            Load();
        }
    }

    // True in a process forked after this client was made. Its factory is unusable there (see
    // runtime/fork.hpp), so the attributes are not touched: the lock below may have been held by a
    // thread that did not survive the fork.
    bool Forked() const noexcept { return runtime::ForkGeneration() != fork_generation; }

    // Bound attributes merged with the per-call ones; the latter win.
    Attributes Merged(const Attributes* call) const {
        Attributes out;
        {
            std::lock_guard<std::mutex> lock(mutex);
            out = bound;
        }
        if (call != nullptr) {
            for (const auto& [name, value] : *call) out[name] = value;
        }
        return out;
    }
    bool HasBound() const {
        std::lock_guard<std::mutex> lock(mutex);
        return !bound.empty();
    }

    void Load() {
        try {
            std::ifstream in(path, std::ios::binary);
            if (!in) return;
            std::stringstream buffer;
            buffer << in.rdbuf();
            const core::Json doc = core::Json::parse(buffer.str(), nullptr, false);
            if (!doc.is_object()) return;
            std::lock_guard<std::mutex> lock(mutex);
            for (auto it = doc.begin(); it != doc.end(); ++it) {
                if (auto value = JsonToValue(it.value())) bound[it.key()] = std::move(*value);
            }
        } catch (const std::exception&) {
            // A damaged file is the same as no file.
        }
    }

    // Called with `mutex` held.
    void SaveLocked() {
        if (path.empty()) return;
        try {
            core::Json doc = core::Json::object();
            for (const auto& [name, value] : bound) doc[name] = ValueToJson(value);
            std::error_code ec;
            const fs::path target(path);
            fs::create_directories(target.parent_path(), ec);
            const fs::path tmp = target.string() + ".tmp";
            {
                std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
                if (!out) return;
                out << doc.dump();
                out.flush();
                if (!out) return;
            }
            fs::permissions(tmp, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
            fs::rename(tmp, target, ec);
            if (ec) {
                fs::remove(target, ec);
                ec.clear();
                fs::rename(tmp, target, ec);
                if (ec) fs::remove(tmp, ec);
            }
        } catch (const std::exception&) {
            // Attributes still work in memory.
        }
    }

    std::string matching_key;
    Options options;
    Key key{""};
    ClientSideFactory factory;
    SplitClient client;
    std::uint64_t fork_generation = runtime::ForkGeneration();
    mutable std::mutex mutex;
    Attributes bound;
    std::string path;
};

split::Config Client::DefaultConfig() {
    split::Config config;
    config.streaming_enabled = true;
    config.features_refresh_rate = std::chrono::seconds(60);
    config.segments_refresh_rate = std::chrono::seconds(60);
    config.events_push_rate = std::chrono::seconds(60);
    config.events_first_push_window = std::chrono::seconds(10);
    return config;
}

Client::Client(const std::string& client_side_sdk_key, const std::string& matching_key, const split::Config& config,
               const Options& options) {
    state_ = std::make_shared<State>(client_side_sdk_key, matching_key, config, options);
}

CreateResult<Client> Client::TryCreate(const std::string& client_side_sdk_key, const std::string& matching_key,
                                       const split::Config& config, const Options& options) {
    return detail::TryCreate<Client>([&] { return Client(client_side_sdk_key, matching_key, config, options); });
}

const std::string& Client::MatchingKey() const { return state_->matching_key; }

#define SPLIT_CLIENT_EVAL(call)                                              \
    if (state_->Forked() || !state_->HasBound()) return state_->client.call; \
    const Attributes merged = state_->Merged(attributes);                    \
    attributes = &merged;                                                    \
    return state_->client.call

std::string Client::GetTreatment(const std::string& flag, const Attributes* attributes,
                                 const EvaluationOptions* options) const {
    SPLIT_CLIENT_EVAL(GetTreatment(state_->key, flag, attributes, options));
}
TreatmentWithConfig Client::GetTreatmentWithConfig(const std::string& flag, const Attributes* attributes,
                                                   const EvaluationOptions* options) const {
    SPLIT_CLIENT_EVAL(GetTreatmentWithConfig(state_->key, flag, attributes, options));
}
TreatmentDetails Client::GetTreatmentDetails(const std::string& flag, const Attributes* attributes,
                                             const EvaluationOptions* options) const {
    SPLIT_CLIENT_EVAL(GetTreatmentDetails(state_->key, flag, attributes, options));
}
Treatments Client::GetTreatments(const std::vector<std::string>& flags, const Attributes* attributes,
                                 const EvaluationOptions* options) const {
    SPLIT_CLIENT_EVAL(GetTreatments(state_->key, flags, attributes, options));
}
TreatmentsWithConfig Client::GetTreatmentsWithConfig(const std::vector<std::string>& flags,
                                                     const Attributes* attributes,
                                                     const EvaluationOptions* options) const {
    SPLIT_CLIENT_EVAL(GetTreatmentsWithConfig(state_->key, flags, attributes, options));
}
Treatments Client::GetTreatmentsByFlagSet(const std::string& flag_set, const Attributes* attributes,
                                          const EvaluationOptions* options) const {
    SPLIT_CLIENT_EVAL(GetTreatmentsByFlagSet(state_->key, flag_set, attributes, options));
}
Treatments Client::GetTreatmentsByFlagSets(const std::vector<std::string>& flag_sets, const Attributes* attributes,
                                           const EvaluationOptions* options) const {
    SPLIT_CLIENT_EVAL(GetTreatmentsByFlagSets(state_->key, flag_sets, attributes, options));
}
TreatmentsWithConfig Client::GetTreatmentsWithConfigByFlagSet(const std::string& flag_set, const Attributes* attributes,
                                                              const EvaluationOptions* options) const {
    SPLIT_CLIENT_EVAL(GetTreatmentsWithConfigByFlagSet(state_->key, flag_set, attributes, options));
}
TreatmentsWithConfig Client::GetTreatmentsWithConfigByFlagSets(const std::vector<std::string>& flag_sets,
                                                               const Attributes* attributes,
                                                               const EvaluationOptions* options) const {
    SPLIT_CLIENT_EVAL(GetTreatmentsWithConfigByFlagSets(state_->key, flag_sets, attributes, options));
}

#undef SPLIT_CLIENT_EVAL

bool Client::Track(const std::string& event_type, std::optional<double> value, const Properties* properties,
                   const std::optional<std::string>& traffic_type) const {
    return state_->client.Track(state_->matching_key, traffic_type.value_or(state_->options.default_traffic_type),
                                event_type, value, properties);
}

bool Client::SetAttribute(const std::string& name, Value value) const {
    if (name.empty() || state_->Forked()) return false;
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->bound[name] = std::move(value);
    state_->SaveLocked();
    return true;
}

bool Client::SetAttributes(const Attributes& attributes) const {
    if (state_->Forked()) return false;
    for (const auto& entry : attributes) {
        if (entry.first.empty()) return false;
    }
    std::lock_guard<std::mutex> lock(state_->mutex);
    for (const auto& [name, value] : attributes) state_->bound[name] = value;
    state_->SaveLocked();
    return true;
}

std::optional<Value> Client::GetAttribute(const std::string& name) const {
    if (state_->Forked()) return std::nullopt;
    std::lock_guard<std::mutex> lock(state_->mutex);
    const auto it = state_->bound.find(name);
    if (it == state_->bound.end()) return std::nullopt;
    return it->second;
}

Attributes Client::GetAttributes() const {
    if (state_->Forked()) return {};
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->bound;
}

bool Client::RemoveAttribute(const std::string& name) const {
    if (state_->Forked()) return false;
    std::lock_guard<std::mutex> lock(state_->mutex);
    const bool removed = state_->bound.erase(name) > 0;
    if (removed) state_->SaveLocked();
    return removed;
}

void Client::ClearAttributes() const {
    if (state_->Forked()) return;
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->bound.clear();
    state_->SaveLocked();
}

bool Client::Flush(std::chrono::milliseconds timeout) const { return state_->client.Flush(timeout); }
void Client::SetUserConsent(UserConsent consent) const { state_->factory.SetUserConsent(consent); }
UserConsent Client::user_consent() const { return state_->factory.user_consent(); }
void Client::On(SdkEvent event, EventHandler handler) const { state_->client.On(event, std::move(handler)); }
void Client::BlockUntilReady(std::chrono::milliseconds timeout) const { state_->factory.BlockUntilReady(timeout); }
bool Client::IsReady() const { return state_->factory.IsReady(); }
Status Client::status() const { return state_->factory.status(); }
SplitManager Client::Manager() const { return state_->factory.Manager(); }
const ClientSideFactory& Client::factory() const { return state_->factory; }
void Client::Destroy() const { state_->factory.Destroy(); }

}  // namespace split::client
