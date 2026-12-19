#include "server_side/localhost.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>

#include "core/error.hpp"

namespace split::runtime {

namespace {

// `_check_exit_conditions`: storage is newer than a file with an explicit `till`.
bool Stale(std::int64_t storage_cn, std::int64_t till) { return storage_cn > till && till != -1; }

std::optional<std::string> ReadFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

std::string Join(const NameSet& names) {
    std::string out;
    for (const auto& n : names) out += (out.empty() ? "" : ",") + n;
    return out;
}

std::string SectionKey(const core::DefinitionSection& s) {
    std::string out = std::to_string(s.till) + ":";
    for (const auto& item : s.items) out += item.dump(-1, ' ', false, core::Json::error_handler_t::replace) + "\n";
    return out;
}

}  // namespace

Localhost::Localhost(LocalhostConfig config, EventSink sink, Logger logger, SyncTimings timings)
    : config_(std::move(config)),
      sink_(std::move(sink)),
      logger_(logger.WithComponent("localhost")),
      timings_(timings),
      format_(core::FormatFromPath(config_.split_file)),
      storage_(std::make_shared<InMemoryStorage>(FlagSetsFilter(config_.flag_sets_filter))),
      health_(std::make_shared<Health>()) {
    UsePositiveRate(config_.features_refresh_rate, LocalhostConfig{}.features_refresh_rate, "featuresRefreshRate",
                    logger_);
    UsePositiveRate(config_.segments_refresh_rate, LocalhostConfig{}.segments_refresh_rate, "segmentsRefreshRate",
                    logger_);
}

Localhost::~Localhost() { stop(); }

void Localhost::OnReady(ReadyCallback callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    ready_callback_ = std::move(callback);
}

void Localhost::Emit(InternalEvent event, const NameSet& names) const {
    if (sink_) sink_(event, names);
}

void Localhost::MarkReady() {
    health_->SetReady();
    ReadyCallback callback;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        callback = ready_callback_;
    }
    if (callback) callback();
}

std::string Localhost::ReadFlags() const {
    auto text = ReadFile(config_.split_file);
    if (!text) throw LocalhostError("Error parsing file " + config_.split_file + ". Make sure it's readable.");
    return std::move(*text);
}

void Localhost::LoadStatic() {
    logger_.Info("Synchronizing feature flags now.");
    const std::string text = ReadFlags();
    std::vector<core::Json> raw;
    try {
        raw =
            format_ == core::FlagFormat::kYaml ? core::ParseYamlDefinitions(text) : core::ParseLegacyDefinitions(text);
    } catch (const core::ParseError& e) {
        throw LocalhostError(e.what());
    }
    std::vector<core::Flag> flags;
    for (const auto& item : raw) {
        try {
            flags.push_back(core::Flag::FromJson(item));
        } catch (const std::exception& e) {
            logger_.Error(std::string("Ignoring feature flag that could not be parsed: ") + e.what());
        }
    }
    const NameSet changed = storage_->ReplaceFlags(std::move(flags), 0);
    health_->RecordSuccess(Resource::kFlags);
    if (!changed.empty()) Emit(InternalEvent::kFlagsUpdated, changed);
}

NameSet Localhost::LoadJson() {
    const std::string text = ReadFlags();
    core::JsonDefinitions defs;
    try {
        defs = core::ParseJsonDefinitions(text, default_seed_);
    } catch (const core::ParseError& e) {
        throw LocalhostError(std::string("Error reading feature flags from json: ") + e.what());
    }
    const std::string key = SectionKey(defs.flags) + "|" + SectionKey(defs.rule_based_segments);
    {
        std::lock_guard<std::mutex> lock(applied_mutex_);
        if (applied_definitions_ == key) return {};
        applied_definitions_ = key;
    }
    const auto snap = storage_->snapshot();
    const bool flags_stale = Stale(snap->flag_change_number(), defs.flags.till);
    const bool rbs_stale = Stale(snap->RuleBasedSegmentChangeNumber(), defs.rule_based_segments.till);
    // Each version of the file is looked at once (above), so these warnings do not repeat on every refresh.
    if (flags_stale) {
        logger_.Warning("The feature flags in " + config_.split_file + " have till " + std::to_string(defs.flags.till) +
                        ", older than the loaded change number " + std::to_string(snap->flag_change_number()) +
                        "; they are ignored. Raise till (or set it to -1) to apply the change.");
    }
    if (rbs_stale) {
        logger_.Warning("The rule-based segments in " + config_.split_file + " have till " +
                        std::to_string(defs.rule_based_segments.till) + ", older than the loaded change number " +
                        std::to_string(snap->RuleBasedSegmentChangeNumber()) +
                        "; they are ignored. Raise till (or set it to -1) to apply the change.");
    }
    NameSet segments;
    if (!flags_stale) {
        std::vector<core::Flag> flags;
        for (const auto& item : defs.flags.items) {
            try {
                flags.push_back(core::Flag::FromJson(item));
            } catch (const std::exception& e) {
                logger_.Error(std::string("Ignoring feature flag that could not be parsed: ") + e.what());
            }
        }
        auto [found, changed] = storage_->UpdateFlags(std::move(flags), defs.flags.till, false);
        segments.insert(found.begin(), found.end());
        if (!changed.empty()) Emit(InternalEvent::kFlagsUpdated, changed);
    }
    if (!rbs_stale) {
        std::vector<core::RuleBasedSegment> rbs;
        for (const auto& item : defs.rule_based_segments.items) {
            try {
                rbs.push_back(core::RuleBasedSegment::FromJson(item));
            } catch (const std::exception& e) {
                logger_.Error(std::string("Ignoring rule-based segment that could not be parsed: ") + e.what());
            }
        }
        auto [found, changed] = storage_->UpdateRuleBasedSegments(std::move(rbs), defs.rule_based_segments.till, false);
        segments.insert(found.begin(), found.end());
        if (changed) Emit(InternalEvent::kRuleBasedSegmentsUpdated, {});
    }
    return segments;
}

bool Localhost::LoadSegment(const std::string& name) {
    const std::string path = config_.segment_directory + "/" + name + ".json";
    const auto text = ReadFile(path);
    core::SegmentFile file;
    try {
        if (!text) throw LocalhostError("Error parsing file " + name + ". Make sure it's readable.");
        file = core::ParseSegmentFile(*text);
    } catch (const std::exception& e) {
        logger_.Error("Could not fetch segment: " + name + " (" + e.what() + ")");
        return false;
    }
    const auto current = storage_->snapshot()->SegmentChangeNumber(name);
    {
        std::lock_guard<std::mutex> lock(applied_mutex_);
        auto it = applied_segments_.find(name);
        if (current && it != applied_segments_.end() && it->second == *text) return true;
        applied_segments_[name] = *text;
    }
    if (!current) {
        // A first load stores the segment under the name inside the file, as Python does.
        if (file.name != name) {
            logger_.Warning("Segment file " + path + " names the segment " + file.name + ", not " + name +
                            "; it is stored as " + file.name + ", so flags that use " + name +
                            " do not see its keys. Make the name in the file match the file name.");
        }
        const bool changed = !file.added.empty();
        storage_->PutSegment(file.name, file.added, file.till);
        if (changed) Emit(InternalEvent::kSegmentsUpdated, {file.name});
        return true;
    }
    if (Stale(*current, file.till)) {
        logger_.Warning("Segment file " + path + " has till " + std::to_string(file.till) +
                        ", older than the loaded change number " + std::to_string(*current) +
                        "; it is ignored. Raise till (or set it to -1) to apply the change.");
        return true;
    }
    if (storage_->UpdateSegment(name, file.added, file.removed, file.till))
        Emit(InternalEvent::kSegmentsUpdated, {name});
    return true;
}

bool Localhost::LoadSegments(std::optional<NameSet> names) {
    const NameSet all = names ? std::move(*names) : storage_->snapshot()->ReferencedSegmentNames();
    bool ok = true;
    for (const auto& name : all) ok = LoadSegment(name) && ok;
    if (ok) health_->RecordSuccess(Resource::kSegments);
    return ok;
}

void Localhost::Synchronize() {
    // Runs on every refresh tick: routine, so DEBUG, like the network synchronization start message.
    logger_.Debug("Synchronizing feature flags now.");
    NameSet segments;
    try {
        segments = LoadJson();
    } catch (const LocalhostError& e) {
        logger_.Error(std::string("Failed syncing feature flags: ") + e.what());
        throw;
    }
    health_->RecordSuccess(Resource::kFlags);
    const auto snap = storage_->snapshot();
    NameSet fresh;
    for (const auto& s : segments) {
        if (!snap->SegmentChangeNumber(s)) fresh.insert(s);
    }
    if (!fresh.empty() && !LoadSegments(fresh)) {
        logger_.Error("Failed to synchronize one or more of these segments: " + Join(fresh));
    }
}

void Localhost::Refresh() {
    if (format_ != core::FlagFormat::kJson) return;
    try {
        Synchronize();
    } catch (const LocalhostError&) {
    }
    LoadSegments(std::nullopt);
}

void Localhost::Start() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (started_) return;
        if (format_ == core::FlagFormat::kJson) {
            started_ = true;
            thread_ = std::thread([this] { Run(); });
            return;
        }
        LoadStatic();
        started_ = true;
    }
    // The ready callback is user code: it runs without the lock, so it may call back into the SDK.
    MarkReady();
}

void Localhost::Run() {
    worker_id_.store(std::this_thread::get_id());
    // An exception leaving a std::thread ends the process; anything Synchronize does not expect is logged here.
    try {
        RunLoop();
    } catch (const std::exception& e) {
        logger_.Error(std::string("The localhost refresh thread stopped on an unexpected error (") + e.what() + "); " +
                      config_.split_file + " is no longer read.");
    } catch (...) {
        logger_.Error("The localhost refresh thread stopped on an unknown error; " + config_.split_file +
                      " is no longer read.");
    }
    if (!health_->IsReady() && !stop_.StopRequested()) MarkReady();
}

void Localhost::RunLoop() {
    if (!health_->IsReady()) {
        Backoff backoff(timings_.on_demand_base, timings_.flags_on_demand_max);
        const unsigned attempts = std::max(timings_.on_demand_retries, 1u);
        bool loaded = false;
        for (unsigned attempt = 1; attempt <= attempts; ++attempt) {
            try {
                Synchronize();
                loaded = true;
                break;
            } catch (const LocalhostError&) {
                // Synchronize logged why.
                if (attempt < attempts) {
                    logger_.Warning("Loading " + config_.split_file + " failed (attempt " + std::to_string(attempt) +
                                    " of " + std::to_string(attempts) + "); retrying.");
                }
            }
            if (attempt < attempts && stop_.WaitFor(backoff.NextWait())) return;
        }
        if (stop_.StopRequested()) return;
        if (!loaded) {
            logger_.Error("Could not load " + config_.split_file + " after " + std::to_string(attempts) +
                          " attempts; the SDK is ready with no feature flags, so evaluations return control" +
                          (config_.refresh_enabled ? " until a refresh can read the file." : "."));
        }
        MarkReady();
    }
    if (!config_.refresh_enabled) return;
    health_->SetMode(SyncMode::kPolling);
    using Clock = std::chrono::steady_clock;
    const Millis flags_every = config_.features_refresh_rate;
    const Millis segments_every = config_.segments_refresh_rate;
    auto next_flags = Clock::now() + flags_every;
    auto next_segments = Clock::now() + segments_every;
    while (true) {
        const auto next = std::min(next_flags, next_segments);
        const auto wait = std::chrono::duration_cast<Millis>(next - Clock::now());
        if (stop_.WaitFor(std::max(wait, Millis(0)))) return;
        const auto now = Clock::now();
        if (now >= next_flags) {
            try {
                Synchronize();
            } catch (const LocalhostError&) {
                // Synchronize logged why; the next refresh tries again.
            }
            next_flags = now + flags_every;
        }
        if (now >= next_segments) {
            LoadSegments(std::nullopt);
            next_segments = now + segments_every;
        }
    }
}

void Localhost::stop() {
    stop_.RequestStop();
    // Callers blocked waiting for readiness must not sleep to their timeout.
    health_->Close();
    // From the ready callback, `stop` runs on the worker thread, which cannot join itself. The thread ends
    // by itself once the callback returns, because the stop was requested; the next `stop` from another
    // thread, or the destructor, joins it. The object must not be destroyed from its own callback.
    if (std::this_thread::get_id() == worker_id_.load()) return;
    std::thread thread;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        thread = std::move(thread_);
    }
    if (thread.joinable()) thread.join();
    health_->SetMode(SyncMode::kIdle);
}

}  // namespace split::runtime
