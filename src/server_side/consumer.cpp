#include "server_side/consumer.hpp"

#include <algorithm>
#include <set>
#include <string>

#include "core/error.hpp"
#include "core/json.hpp"

namespace split::runtime {

namespace {

std::string S(const std::string& value) { return core::JsonDumps(core::Json(value)); }

std::string OptS(const std::optional<std::string>& value) { return value ? S(*value) : "null"; }

template <typename F>
void EachMatcher(const std::vector<core::Condition>& conditions, F f) {
    for (const auto& c : conditions) {
        for (const auto& m : c.matchers) f(m);
    }
}

}  // namespace

namespace {

// Logs a stored definition that failed to parse by its name and the reason, never the raw text: a definition
// carries whitelisted and excluded user keys. A JSON syntax error's message quotes the input, so it is replaced.
void LogUnparsable(const Logger& logger, const char* what, const std::string& raw, const std::exception& e) {
    const core::Json json = core::Json::parse(raw, nullptr, false);
    std::string name = "unknown";
    if (json.is_object()) {
        const auto it = json.find("name");
        if (it != json.end() && it->is_string()) name = "'" + it->get<std::string>() + "'";
    }
    const std::string reason = json.is_discarded() ? "invalid JSON" : e.what();
    logger.Error(std::string("Could not parse ") + what + " " + name + ": " + reason);
}

}  // namespace

std::optional<core::Flag> ParseStoredFlag(const std::string& raw, const Logger& logger) {
    try {
        return core::Flag::Parse(raw);
    } catch (const std::exception& e) {
        LogUnparsable(logger, "feature flag", raw, e);
        return std::nullopt;
    }
}

std::optional<core::RuleBasedSegment> ParseStoredRuleBasedSegment(const std::string& raw, const Logger& logger) {
    try {
        return core::RuleBasedSegment::Parse(raw);
    } catch (const std::exception& e) {
        LogUnparsable(logger, "rule based segment", raw, e);
        return std::nullopt;
    }
}

NameSet FlagDependencies(const core::Flag& flag) {
    NameSet out;
    for (const auto& p : flag.prerequisites) out.insert(p.flag);
    EachMatcher(flag.conditions, [&](const core::Matcher& m) {
        if (const auto* d = std::get_if<core::kind::Dependency>(&m.kind)) out.insert(d->flag);
    });
    return out;
}

NameSet RuleBasedSegmentNames(const core::Flag& flag) {
    NameSet out;
    EachMatcher(flag.conditions, [&](const core::Matcher& m) {
        if (const auto* r = std::get_if<core::kind::InRuleBasedSegment>(&m.kind)) out.insert(r->segment);
    });
    return out;
}

NameSet RuleBasedSegmentNames(const core::RuleBasedSegment& segment) {
    NameSet out;
    EachMatcher(segment.conditions, [&](const core::Matcher& m) {
        if (const auto* r = std::get_if<core::kind::InRuleBasedSegment>(&m.kind)) out.insert(r->segment);
    });
    for (const auto& e : segment.excluded_segments) {
        if (e.kind == core::ExcludedSegmentType::kRuleBased) out.insert(e.name);
    }
    return out;
}

std::string Metadata::Wrapper() const {
    return "{\"s\": " + S(sdk.sdk_version) + ", \"n\": " + S(sdk.machine_name) + ", \"i\": " + S(sdk.machine_ip) + "}";
}

std::string Metadata::Field() const { return sdk.sdk_version + "/" + sdk.machine_name + "/" + sdk.machine_ip; }

std::string Metadata::impression(const core::Impression& i) const {
    return "{\"m\": " + Wrapper() + ", \"i\": {\"k\": " + S(i.key_name) + ", \"b\": " + OptS(i.bucketing_key) +
           ", \"f\": " + S(i.feature) + ", \"t\": " + S(i.treatment) + ", \"r\": " + OptS(i.label) +
           ", \"c\": " + (i.change_number ? std::to_string(*i.change_number) : "null") +
           ", \"m\": " + std::to_string(i.time) + ", \"properties\": " + OptS(i.properties) + "}}";
}

std::string Metadata::event(const core::Event& e) const {
    return "{\"e\": {\"key\": " + S(e.key) + ", \"trafficTypeName\": " + S(e.traffic_type_name) +
           ", \"eventTypeId\": " + S(e.event_type_id) +
           ", \"value\": " + (e.value ? core::JsonDumps(*e.value) : "null") +
           ", \"timestamp\": " + std::to_string(e.timestamp) +
           ", \"properties\": " + (e.properties ? core::JsonDumps(*e.properties) : "null") + "}, \"m\": " + Wrapper() +
           "}";
}

std::string Metadata::LatencyField(Operation operation, std::int64_t latency_ms) const {
    return Field() + "/" + MethodValue(operation) + "/" + std::to_string(LatencyBucketMs(latency_ms));
}

std::string Metadata::ExceptionField(Operation operation) const { return Field() + "/" + MethodValue(operation); }

std::string Metadata::InitConfig(std::size_t active, std::size_t redundant, const std::string& storage_type) const {
    return "{\"aF\": " + std::to_string(active) + ", \"rF\": " + std::to_string(redundant) +
           ", \"sT\": " + S(storage_type) + ", \"oM\": 1, \"t\": []}";
}

const char* MethodValue(Operation operation) {
    if (operation.track) return "track";
    switch (operation.method) {
        case core::Method::kTreatment: return "treatment";
        case core::Method::kTreatments: return "treatments";
        case core::Method::kTreatmentWithConfig: return "treatment_with_config";
        case core::Method::kTreatmentsWithConfig: return "treatments_with_config";
        case core::Method::kTreatmentsByFlagSet: return "treatments_by_flag_set";
        case core::Method::kTreatmentsByFlagSets: return "treatments_by_flag_sets";
        case core::Method::kTreatmentsWithConfigByFlagSet: return "treatments_with_config_by_flag_set";
        case core::Method::kTreatmentsWithConfigByFlagSets: return "treatments_with_config_by_flag_sets";
    }
    return "treatment";
}

std::vector<std::string> UniqueKeysEntries(const core::UniqueKeysTracker::Keys& uniques) {
    std::vector<std::string> features;
    for (const auto& [f, _] : uniques) features.push_back(f);
    std::sort(features.begin(), features.end());
    std::vector<std::string> out;
    for (const auto& f : features) {
        const auto& set = uniques.at(f);
        const std::set<std::string> keys(set.begin(), set.end());
        std::string ks;
        for (const auto& k : keys) ks += (ks.empty() ? "" : ", ") + S(k);
        out.push_back("{\"f\": " + S(f) + ", \"ks\": [" + ks + "]}");
    }
    return out;
}

std::vector<std::pair<std::string, std::int64_t>> CountFields(const std::vector<core::CountPerFeature>& counts) {
    std::vector<std::pair<std::string, std::int64_t>> out;
    for (const auto& c : counts) out.emplace_back(c.feature + "::" + std::to_string(c.time_frame), c.count);
    return out;
}

namespace {
constexpr std::size_t kLocalCacheMaxSize = 100;
}  // namespace

ConsumerStorage::ConsumerStorage(std::shared_ptr<ConsumerBackend> backend, std::optional<Millis> local_cache_ttl,
                                 Logger logger)
    // The TTL is compared with a nanosecond clock reading, so an unbounded value is clamped, not left to wrap.
    : backend_(std::move(backend)),
      ttl_(local_cache_ttl ? std::optional<Millis>(ClampDuration(*local_cache_ttl)) : std::nullopt),
      logger_(logger.WithComponent("consumer")) {}

std::unique_ptr<ConsumerView> ConsumerStorage::View() const { return std::make_unique<ConsumerView>(*this); }

void ConsumerStorage::LogReadError(const std::string& message, const StoreError& e) const {
    std::optional<std::string> suffix;
    {
        std::lock_guard<std::mutex> lock(throttles_mutex_);
        auto it = read_error_throttles_.try_emplace(message, std::chrono::seconds(10)).first;
        suffix = it->second.Next();
    }
    if (suffix) logger_.Error(message + " (" + LoggableText(e) + ")" + *suffix);
}

template <typename T>
std::optional<T> ConsumerStorage::Get(Cache<T>& cache, const std::string& key) const {
    if (!ttl_) return std::nullopt;
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = cache.entries.find(key);
    if (it == cache.entries.end() || std::chrono::steady_clock::now() - it->second.first >= *ttl_) return std::nullopt;
    return it->second.second;
}

template <typename T>
void ConsumerStorage::Put(Cache<T>& cache, const std::string& key, T value) const {
    if (!ttl_) return;
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    for (auto it = cache.entries.begin(); it != cache.entries.end();) {
        it = now - it->second.first >= *ttl_ ? cache.entries.erase(it) : std::next(it);
    }
    if (cache.entries.size() >= kLocalCacheMaxSize && cache.entries.count(key) == 0) {
        auto oldest = std::min_element(cache.entries.begin(), cache.entries.end(),
                                       [](const auto& a, const auto& b) { return a.second.first < b.second.first; });
        if (oldest != cache.entries.end()) cache.entries.erase(oldest);
    }
    cache.entries[key] = {now, std::move(value)};
}

std::vector<std::shared_ptr<const core::Flag>> ConsumerStorage::FetchFlags(
    const std::vector<std::string>& names) const {
    std::vector<std::shared_ptr<const core::Flag>> out(names.size());
    std::vector<std::size_t> missing;
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (auto cached = Get(flags_, names[i])) {
            out[i] = *cached;
        } else {
            missing.push_back(i);
        }
    }
    if (missing.empty()) return out;
    std::vector<std::string> wanted;
    for (auto i : missing) wanted.push_back(names[i]);
    auto fetched = backend_->Flags(wanted);
    for (std::size_t j = 0; j < missing.size(); ++j) {
        std::shared_ptr<const core::Flag> flag;
        if (j < fetched.size() && fetched[j]) flag = std::make_shared<const core::Flag>(std::move(*fetched[j]));
        Put(flags_, names[missing[j]], flag);
        out[missing[j]] = std::move(flag);
    }
    return out;
}

std::optional<bool> ConsumerStorage::CachedTrafficType(const std::string& name) const {
    return Get(traffic_types_, name);
}

void ConsumerStorage::CacheTrafficType(const std::string& name, bool found) const { Put(traffic_types_, name, found); }

std::vector<core::Flag> ConsumerStorage::AllFlags() const {
    std::vector<core::Flag> out;
    for (auto& f : backend_->Flags(backend_->FlagNames())) {
        if (f) out.push_back(std::move(*f));
    }
    return out;
}

std::vector<std::string> ConsumerStorage::FlagNames() const { return backend_->FlagNames(); }

void ConsumerView::Load(std::optional<std::string_view> key, const std::vector<std::string>& names) const {
    Prefetched out;
    if (key) out.key = std::string(*key);
    NameSet seen;
    NameSet seen_rbs;
    NameSet segments;
    std::vector<std::string> pending;
    for (const auto& n : names) {
        if (seen.insert(n).second) pending.push_back(n);
    }
    std::vector<std::string> pending_rbs;
    while (!pending.empty() || !pending_rbs.empty()) {
        std::vector<std::string> next;
        std::vector<std::string> next_rbs;
        std::vector<std::shared_ptr<const core::Flag>> flags;
        try {
            if (!pending.empty()) flags = storage_.FetchFlags(pending);
        } catch (const StoreError& e) {
            storage_.LogReadError(
                "Fetching feature flags from storage failed; evaluations of the flags that could not be read return "
                "control",
                e);
        }
        for (std::size_t i = 0; i < pending.size() && i < flags.size(); ++i) {
            if (!flags[i]) continue;
            for (const auto& d : FlagDependencies(*flags[i])) {
                if (seen.insert(d).second) next.push_back(d);
            }
            for (const auto& r : RuleBasedSegmentNames(*flags[i])) {
                if (seen_rbs.insert(r).second) next_rbs.push_back(r);
            }
            const auto used = SegmentNames(*flags[i]);
            segments.insert(used.begin(), used.end());
            out.flags.emplace(pending[i], flags[i]);
        }
        std::vector<std::optional<core::RuleBasedSegment>> rbs;
        try {
            if (!pending_rbs.empty()) rbs = storage_.backend()->RuleBasedSegments(pending_rbs);
        } catch (const StoreError& e) {
            storage_.LogReadError(
                "Fetching rule-based segments from storage failed; keys are treated as outside the segments that "
                "could not be read",
                e);
        }
        for (std::size_t i = 0; i < pending_rbs.size() && i < rbs.size(); ++i) {
            if (!rbs[i]) continue;
            for (const auto& r : RuleBasedSegmentNames(*rbs[i])) {
                if (seen_rbs.insert(r).second) next_rbs.push_back(r);
            }
            const auto used = SegmentNames(*rbs[i]);
            segments.insert(used.begin(), used.end());
            out.rule_based_segments.emplace(pending_rbs[i], std::move(*rbs[i]));
        }
        pending = std::move(next);
        pending_rbs = std::move(next_rbs);
    }
    if (key && !segments.empty()) {
        const std::vector<std::string> list(segments.begin(), segments.end());
        try {
            const auto found = storage_.backend()->SegmentMemberships(list, std::string(*key));
            for (std::size_t i = 0; i < list.size() && i < found.size(); ++i) {
                if (found[i]) out.member_of.insert(list[i]);
            }
        } catch (const StoreError& e) {
            storage_.LogReadError(
                "Reading segment memberships from storage failed; the key is treated as outside those segments", e);
        }
    }
    data_ = std::move(out);
}

void ConsumerView::Prefetch(std::optional<std::string_view> key, const std::vector<std::string>& flags) const {
    if (!data_) Load(key, flags);
}

const core::Flag* ConsumerView::flag(std::string_view name) const {
    if (!data_) return nullptr;
    const auto it = data_->flags.find(std::string(name));
    return it == data_->flags.end() ? nullptr : it->second.get();
}

const core::RuleBasedSegment* ConsumerView::rule_based_segment(std::string_view name) const {
    if (!data_) return nullptr;
    const auto it = data_->rule_based_segments.find(std::string(name));
    return it == data_->rule_based_segments.end() ? nullptr : &it->second;
}

bool ConsumerView::SegmentContains(std::string_view segment, std::string_view key) const {
    if (data_ && data_->key && *data_->key == key) return data_->member_of.count(std::string(segment)) > 0;
    try {
        const auto found = storage_.backend()->SegmentMemberships({std::string(segment)}, std::string(key));
        return !found.empty() && found[0];
    } catch (const StoreError& e) {
        storage_.LogReadError(
            "Reading segment memberships from storage failed; the key is treated as outside those segments", e);
        return false;
    }
}

std::vector<std::string> ConsumerView::FlagNamesBySets(const std::vector<std::string>& flag_sets) const {
    try {
        const auto names = storage_.backend()->FlagSetMembers(flag_sets);
        const NameSet unique(names.begin(), names.end());
        return {unique.begin(), unique.end()};
    } catch (const StoreError& e) {
        storage_.LogReadError("Reading flag set members from storage failed; the call finds no flags in those sets", e);
        return {};
    }
}

bool ConsumerView::TrafficTypeExists(std::string_view traffic_type) const {
    const std::string name(traffic_type);
    if (auto cached = storage_.CachedTrafficType(name)) return *cached;
    bool found = false;
    try {
        found = storage_.backend()->TrafficTypeCount(name) > 0;
    } catch (const StoreError& e) {
        storage_.LogReadError("Reading traffic types from storage failed; the traffic type is treated as unknown", e);
        return false;
    }
    storage_.CacheTrafficType(name, found);
    return found;
}

ConsumerRecorder::ConsumerRecorder(std::shared_ptr<ConsumerBackend> backend, Metadata metadata,
                                   core::ImpressionsMode mode, Logger logger)
    : backend_(std::move(backend)),
      metadata_(std::move(metadata)),
      logger_(logger.WithComponent("consumer")),
      telemetry_(std::make_shared<TelemetryStorage>()),
      manager_(mode),
      unique_keys_(core::kUniqueKeysCacheSize) {}

WriteResult ConsumerRecorder::write(const std::vector<Write>& writes, const std::string& what) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        try {
            backend_->write(writes);
            return WriteResult::kStored;
        } catch (const UncertainWriteError& e) {
            logger_.Error("Error recording " + what +
                          "; part of it may have been stored, so it is not retried: " + LoggableText(e));
            return WriteResult::kUncertain;
        } catch (const std::exception& e) {
            if (attempt == 0) {
                logger_.Warning("Writing " + what + " to storage failed, retrying: " + LoggableText(e));
            } else {
                logger_.Error("Error recording " + what + ": " + LoggableText(e));
            }
        }
    }
    return WriteResult::kFailed;
}

std::vector<core::Impression> ConsumerRecorder::RecordTreatment(Operation operation, std::int64_t latency_ms,
                                                                std::vector<core::DecoratedImpression> impressions) {
    telemetry_->RecordLatency(operation, latency_ms);
    if (impressions.empty()) return {};
    std::vector<std::pair<core::Impression, bool>> pairs;
    for (auto& d : impressions) pairs.emplace_back(std::move(d.impression), d.disabled);
    std::pair<core::ProcessedImpressions, std::size_t> result;
    {
        std::lock_guard<std::mutex> lock(manager_mutex_);
        result = manager_.Process(std::move(pairs), NowMs());
    }
    auto& processed = result.first;
    if (result.second > 0)
        telemetry_->RecordCounter(Counter::kImpressionsDeduped, static_cast<std::int64_t>(result.second));
    if (!processed.to_log.empty()) {
        Write entries{Write::Kind::kImpressions, {}, {}, {}, {}};
        for (const auto& i : processed.to_log) entries.items.push_back(metadata_.impression(i));
        Write latency{Write::Kind::kLatency, {}, {}, metadata_.LatencyField(operation, latency_ms), {}};
        const bool ok = write({std::move(entries), std::move(latency)}, "impressions") == WriteResult::kStored;
        telemetry_->RecordCounter(ok ? Counter::kImpressionsQueued : Counter::kImpressionsDropped,
                                  static_cast<std::int64_t>(processed.to_log.size()));
    }
    if (!processed.to_count.empty()) {
        std::lock_guard<std::mutex> lock(counter_mutex_);
        counter_.Track(processed.to_count, 1);
    }
    if (!processed.unique_keys.empty()) {
        bool full = false;
        {
            std::lock_guard<std::mutex> lock(unique_keys_mutex_);
            for (const auto& [key, feature] : processed.unique_keys) unique_keys_.Track(key, feature);
            full = unique_keys_.IsFull();
        }
        if (full && on_unique_keys_full) on_unique_keys_full();
    }
    return std::move(processed.for_listener);
}

bool ConsumerRecorder::RecordEvent(const core::Event& event, std::int64_t latency_ms) {
    telemetry_->RecordLatency(Operation::TrackCall(), latency_ms);
    const bool stored =
        write({Write{Write::Kind::kEvents, {metadata_.event(event)}, {}, {}, {}},
               Write{Write::Kind::kLatency, {}, {}, metadata_.LatencyField(Operation::TrackCall(), latency_ms), {}}},
              "events") == WriteResult::kStored;
    telemetry_->RecordCounter(stored ? Counter::kEventsQueued : Counter::kEventsDropped, 1);
    return stored;
}

void ConsumerRecorder::RecordException(Operation operation) {
    telemetry_->RecordException(operation);
    write({Write{Write::Kind::kException, {}, {}, metadata_.ExceptionField(operation), {}}}, "exception stats");
}

bool ConsumerRecorder::FlushCounts() {
    std::vector<core::CountPerFeature> counts;
    {
        std::lock_guard<std::mutex> lock(counter_mutex_);
        counts = counter_.PopAll();
    }
    if (counts.empty()) return true;
    const auto result =
        write({Write{Write::Kind::kImpressionCounts, {}, CountFields(counts), {}, {}}}, "impression counts");
    if (result == WriteResult::kStored) return true;
    if (result == WriteResult::kUncertain) return false;
    std::lock_guard<std::mutex> lock(counter_mutex_);
    counter_.Restore(counts);
    return false;
}

bool ConsumerRecorder::FlushUniqueKeys() {
    core::UniqueKeysTracker::Keys uniques;
    {
        std::lock_guard<std::mutex> lock(unique_keys_mutex_);
        uniques = unique_keys_.PopAll().first;
    }
    if (uniques.empty()) return true;
    const auto result = write({Write{Write::Kind::kUniqueKeys, UniqueKeysEntries(uniques), {}, {}, {}}}, "unique keys");
    if (result == WriteResult::kStored) return true;
    if (result == WriteResult::kUncertain) return false;
    std::lock_guard<std::mutex> lock(unique_keys_mutex_);
    for (const auto& [feature, keys] : uniques) unique_keys_.Restore(feature, {keys.begin(), keys.end()});
    return false;
}

void ConsumerRecorder::ClearUniqueKeysFilter() {
    std::lock_guard<std::mutex> lock(unique_keys_mutex_);
    unique_keys_.ClearFilter();
}

Consumer::Consumer(RuntimeConfig config, std::shared_ptr<ConsumerBackend> backend,
                   std::optional<Millis> local_cache_ttl)
    : config_(std::move(config).Normalized()),
      storage_(std::make_shared<ConsumerStorage>(backend, local_cache_ttl, config_.logger)),
      recorder_(std::make_shared<ConsumerRecorder>(backend, Metadata{SdkMetadata::FromConfig(config_)},
                                                   config_.impressions_mode, config_.logger)),
      health_(std::make_shared<Health>()),
      created_at_(std::chrono::steady_clock::now()) {
    recorder_->on_unique_keys_full = [this] {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            flush_requested_ = true;
        }
        flush_early_.notify_all();
    };
}

Consumer::~Consumer() { stop(); }

void Consumer::OnReady(ReadyCallback callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    ready_callback_ = std::move(callback);
}

void Consumer::Start() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_ || stopped_) return;
    started_ = true;
    thread_ = std::thread([this] { Run(); });
}

void Consumer::stop() {
    // The worker thread cannot join itself. A stop from there leaves `stopped_` alone, so that the next
    // `stop`, from another thread, still takes over and joins.
    const bool on_worker = std::this_thread::get_id() == worker_id_.load();
    if (!on_worker) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopped_) return;
        stopped_ = true;
    }
    stop_.RequestStop();
    // Callers blocked waiting for readiness must not sleep to their timeout.
    health_->Close();
    {
        std::lock_guard<std::mutex> lock(mutex_);
    }
    flush_early_.notify_all();
    if (on_worker) return;
    if (thread_.joinable()) thread_.join();
}

void Consumer::Run() {
    worker_id_.store(std::this_thread::get_id());
    using Clock = std::chrono::steady_clock;
    Millis delay(1000);
    int failed_attempts = 0;
    while (!health_->IsReady()) {
        try {
            recorder_->backend()->Ping();
        } catch (const std::exception& e) {
            ++failed_attempts;
            config_.logger.Error("Could not reach the storage, retrying in " + std::to_string(delay.count()) +
                                 " ms: " + e.what());
            if (stop_.WaitFor(delay)) break;
            delay = std::min(delay * 2, Millis(30'000));
            continue;
        }
        health_->SetReady();
        config_.logger.Info(
            std::string("SDK is ready: connected to the ") + recorder_->backend()->StorageType() + " storage in " +
            std::to_string(std::chrono::duration_cast<Millis>(Clock::now() - created_at_).count()) + " ms" +
            (failed_attempts > 0 ? " after " + std::to_string(failed_attempts) + " failed attempts" : std::string()) +
            "; feature flags are read from it on each evaluation.");
        recorder_->telemetry()->RecordReadyTime(
            std::chrono::duration_cast<Millis>(std::chrono::steady_clock::now() - created_at_).count());
        ReadyCallback callback;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            callback = ready_callback_;
        }
        if (callback) callback();
        const auto& init = config_.telemetry_init;
        const Metadata& m = recorder_->metadata();
        recorder_->write(
            {Write{Write::Kind::kInitConfig,
                   {},
                   {},
                   m.Field(),
                   m.InitConfig(init.active_factories, init.redundant_factories, recorder_->backend()->StorageType())}},
            "init config");
    }
    const auto start = Clock::now();
    auto next_counts = start + config_.impressions_count_refresh_rate;
    auto next_unique_keys = start + config_.unique_keys_refresh_rate;
    auto next_clear = start + config_.unique_keys_clear_rate;
    while (!stop_.StopRequested()) {
        bool early = false;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            flush_early_.wait_until(lock, std::min({next_counts, next_unique_keys, next_clear}),
                                    [&] { return flush_requested_ || stop_.StopRequested(); });
            early = flush_requested_;
            flush_requested_ = false;
        }
        if (stop_.StopRequested()) break;
        const auto now = Clock::now();
        if (now >= next_counts) {
            recorder_->FlushCounts();
            next_counts = now + config_.impressions_count_refresh_rate;
        }
        if (early || now >= next_unique_keys) {
            recorder_->FlushUniqueKeys();
            next_unique_keys = now + config_.unique_keys_refresh_rate;
        }
        if (now >= next_clear) {
            recorder_->ClearUniqueKeysFilter();
            next_clear = now + config_.unique_keys_clear_rate;
        }
    }
    const auto deadline = Clock::now() + config_.flush_timeout;
    Millis wait(100);
    while (true) {
        const bool counts = recorder_->FlushCounts();
        const bool keys = recorder_->FlushUniqueKeys();
        if (counts && keys) break;
        const auto now = Clock::now();
        if (now >= deadline) {
            config_.logger.Warning(
                "Writing impression counts and unique keys on destroy timed out; they were not stored");
            break;
        }
        std::this_thread::sleep_for(std::min<Clock::duration>(wait, deadline - now));
        wait = std::min(wait * 2, Millis(1000));
    }
}

}  // namespace split::runtime
