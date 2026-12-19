#include "server_side/pluggable.hpp"

#include "core/json.hpp"

namespace split::runtime {

namespace {

// Runs a wrapper call, turning any exception into StoreError.
template <typename F>
auto Guarded(F f) -> decltype(f()) {
    try {
        return f();
    } catch (const StoreError&) {
        throw;
    } catch (const std::exception& e) {
        throw StoreError(e.what(), true);
    } catch (...) {
        throw StoreError("storage wrapper raised an unknown exception");
    }
}

}  // namespace

PluggableBackend::PluggableBackend(std::shared_ptr<StorageWrapper> wrapper, const std::optional<std::string>& prefix,
                                   Logger logger)
    : wrapper_(std::move(wrapper)),
      prefix_(prefix && !prefix->empty() ? *prefix + "." : ""),
      logger_(logger.WithComponent("pluggable")) {}

std::vector<std::optional<std::string>> PluggableBackend::GetMany(const std::string& tmpl,
                                                                  const std::vector<std::string>& names) {
    if (names.empty()) return {};
    std::vector<std::string> keys;
    for (const auto& n : names) keys.push_back(key(tmpl + n));
    auto values = Guarded([&] { return wrapper_->GetMany(keys); });
    if (values.size() != keys.size()) {
        throw StoreError("get_many returned " + std::to_string(values.size()) + " values for " +
                         std::to_string(keys.size()) + " keys");
    }
    return values;
}

std::vector<std::optional<core::Flag>> PluggableBackend::Flags(const std::vector<std::string>& names) {
    std::vector<std::optional<core::Flag>> out;
    for (const auto& raw : GetMany("SPLITIO.split.", names)) {
        out.push_back(raw ? ParseStoredFlag(*raw, logger_) : std::nullopt);
    }
    return out;
}

std::vector<std::optional<core::RuleBasedSegment>> PluggableBackend::RuleBasedSegments(
    const std::vector<std::string>& names) {
    std::vector<std::optional<core::RuleBasedSegment>> out;
    for (const auto& raw : GetMany("SPLITIO.rbsegment.", names)) {
        out.push_back(raw ? ParseStoredRuleBasedSegment(*raw, logger_) : std::nullopt);
    }
    return out;
}

std::vector<bool> PluggableBackend::SegmentMemberships(const std::vector<std::string>& segments, const std::string& k) {
    std::vector<bool> out;
    for (const auto& s : segments) {
        out.push_back(Guarded([&] { return wrapper_->ItemContains(key("SPLITIO.segment." + s), k); }));
    }
    return out;
}

std::vector<std::string> PluggableBackend::FlagSetMembers(const std::vector<std::string>& sets) {
    std::vector<std::string> out;
    for (const auto& raw : GetMany("SPLITIO.flagSet.", sets)) {
        if (!raw) continue;
        const core::Json parsed = core::Json::parse(*raw, nullptr, false);
        if (!parsed.is_array()) continue;
        for (const auto& v : parsed) {
            if (v.is_string()) out.push_back(v.get<std::string>());
        }
    }
    return out;
}

std::int64_t PluggableBackend::TrafficTypeCount(const std::string& traffic_type) {
    return Guarded([&] { return wrapper_->Get(key("SPLITIO.trafficType." + traffic_type)); }) ? 1 : 0;
}

std::vector<std::string> PluggableBackend::FlagNames() {
    const std::string prefix = key("SPLITIO.split.");
    std::vector<std::string> out;
    for (auto& k : Guarded([&] { return wrapper_->GetKeysByPrefix(prefix); })) {
        if (k.rfind(prefix, 0) == 0) out.push_back(k.substr(prefix.size()));
    }
    return out;
}

void PluggableBackend::expire(const std::string& k) {
    try {
        Guarded([&] {
            wrapper_->Expire(k, kKeyTtlSeconds);
            return 0;
        });
    } catch (const StoreError& e) {
        logger_.Warning("Could not set the TTL of " + k + ": " + LoggableText(e));
    }
}

void PluggableBackend::Push(const std::string& list, const std::vector<std::string>& items) {
    if (items.empty()) return;
    const std::string k = key(list);
    if (Guarded([&] { return wrapper_->PushItems(k, items); }) == static_cast<std::int64_t>(items.size())) expire(k);
}

void PluggableBackend::Increment(const std::string& counter, std::int64_t delta) {
    const std::string k = key(counter);
    if (Guarded([&] { return wrapper_->Increment(k, delta); }) == delta) expire(k);
}

void PluggableBackend::Telemetry(const Write& w) {
    switch (w.kind) {
        case Write::Kind::kLatency: Increment("SPLITIO.telemetry.latencies::" + w.field, 1); break;
        case Write::Kind::kException: Increment("SPLITIO.telemetry.exceptions::" + w.field, 1); break;
        case Write::Kind::kInitConfig:
            Guarded([&] {
                wrapper_->Set(key("SPLITIO.telemetry.init::" + w.field), w.value);
                return 0;
            });
            break;
        default: break;
    }
}

void PluggableBackend::write(const std::vector<Write>& writes) {
    // Wrapper calls applied so far. A call that throws did not take effect, so a failure before
    // the first one leaves nothing stored; a later failure leaves part of the batch stored.
    std::size_t applied = 0;
    const auto apply = [&](auto f) {
        try {
            f();
        } catch (const StoreError& e) {
            if (applied == 0) throw;
            throw UncertainWriteError(std::string(e.what()) + " (after part of the batch was stored)",
                                      e.from_application());
        }
        ++applied;
    };
    bool only_telemetry = true;
    for (const auto& w : writes) {
        switch (w.kind) {
            case Write::Kind::kImpressions: apply([&] { Push("SPLITIO.impressions", w.items); }); break;
            case Write::Kind::kEvents: apply([&] { Push("SPLITIO.events", w.items); }); break;
            case Write::Kind::kUniqueKeys: apply([&] { Push("SPLITIO.uniquekeys", w.items); }); break;
            case Write::Kind::kImpressionCounts:
                for (const auto& [field, count] : w.counts) {
                    apply([&, &field = field, &count = count] {
                        Increment("SPLITIO.impressions.count." + field, count);
                    });
                }
                break;
            default: continue;
        }
        only_telemetry = false;
    }
    for (const auto& w : writes) {
        if (w.kind != Write::Kind::kLatency && w.kind != Write::Kind::kException && w.kind != Write::Kind::kInitConfig)
            continue;
        try {
            apply([&] { Telemetry(w); });
        } catch (const StoreError& e) {
            if (only_telemetry) throw;
            logger_.Warning(std::string("Could not write telemetry to storage: ") + LoggableText(e));
        }
    }
}

void PluggableBackend::Ping() {
    Guarded([&] {
        wrapper_->Ping();
        return 0;
    });
}

}  // namespace split::runtime
