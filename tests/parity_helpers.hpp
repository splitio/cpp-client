#ifndef SPLIT_TESTS_PARITY_HELPERS_HPP_
#define SPLIT_TESTS_PARITY_HELPERS_HPP_

// Shared pieces of the tests/parity_*_test.cpp files: a loopback backend for a client-side factory that
// serves one flag (`vip`, on for the keys in the segment `vip`), per-key memberships and a flag you can
// change, and that records everything the SDK posts. Everything is `inline` so each test file can include it.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "check.hpp"
#include "core/json.hpp"
#include "mock_server.hpp"
#include "split/client_side.hpp"

namespace split_test::parity {

using split::core::Json;

inline bool EndsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

template <typename F>
bool WaitUntil(F ready, std::chrono::milliseconds limit = std::chrono::seconds(10)) {
    const auto give_up = std::chrono::steady_clock::now() + limit;
    while (!ready()) {
        if (std::chrono::steady_clock::now() >= give_up) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

// Waits long enough for several polling periods (the backend polls every 50 ms) to prove something did not happen.
inline void Settle() { std::this_thread::sleep_for(std::chrono::milliseconds(400)); }

// "vip": on for the keys in the segment `vip`, off for the others.
inline Json VipFlag(std::int64_t change_number) {
    const Json matcher{{"keySelector", {{"trafficType", "user"}}},
                       {"matcherType", "IN_SEGMENT"},
                       {"negate", false},
                       {"userDefinedSegmentMatcherData", {{"segmentName", "vip"}}}};
    return Json{
        {"trafficTypeName", "user"},
        {"name", "vip"},
        {"trafficAllocation", 100},
        {"trafficAllocationSeed", 1},
        {"seed", 1},
        {"status", "ACTIVE"},
        {"killed", false},
        {"defaultTreatment", "off"},
        {"changeNumber", change_number},
        {"algo", 2},
        {"conditions", Json::array({Json{{"conditionType", "ROLLOUT"},
                                         {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                         {"partitions", Json::array({Json{{"treatment", "on"}, {"size", 100}}})},
                                         {"label", "vip"}}})}};
}

// The log lines the SDK wrote, with their level.
struct Logs {
    std::mutex mutex;
    std::vector<std::pair<split::LogLevel, std::string>> lines;

    void Add(split::LogLevel level, const std::string& message) {
        std::lock_guard<std::mutex> lock(mutex);
        lines.emplace_back(level, message);
    }
    bool Contains(const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& line : lines) {
            if (line.second.find(text) != std::string::npos) return true;
        }
        return false;
    }
    std::vector<std::pair<split::LogLevel, std::string>> Snapshot() {
        std::lock_guard<std::mutex> lock(mutex);
        return lines;
    }
};

// One impression as the SDK posted it.
struct PostedImpression {
    std::string feature;
    std::string key;
    std::string treatment;
    std::string label;
};

// What the SDK posted, as plain values.
struct Posted {
    std::vector<PostedImpression> impressions;
    std::size_t events = 0;
    std::set<std::string> event_keys;
    // Unique keys (`v1/keys/cs`): key -> features.
    std::map<std::string, std::set<std::string>> unique_keys;
    // Impression counts (`testImpressions/count`): feature -> total.
    std::map<std::string, std::int64_t> counts;
};

class Backend {
public:
    Backend()
        : server_([this](const split_test::Request& r) -> split_test::Response {
              if (EndsWith(r.path, "/splitChanges")) return Flags(r);
              const std::string prefix = "/api/memberships/";
              if (r.raw_path.rfind(prefix, 0) != 0) return {200, ""};
              const std::string key = r.raw_path.substr(prefix.size());
              std::lock_guard<std::mutex> lock(mutex_);
              const auto delay = delays_.find(key);
              const int wait = delay == delays_.end() ? 0 : delay->second;
              const bool vip = vips_.count(key) > 0;
              return {200, std::string(R"({"ms":{"k":[)") + (vip ? R"({"n":"vip"})" : "") + R"(]},"ls":{"k":[]}})",
                      wait};
          }) {}

    // The key joins the segment `vip` the next time its memberships are polled.
    void MakeVip(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        vips_.insert(key);
    }
    void Delay(const std::string& key, int ms) {
        std::lock_guard<std::mutex> lock(mutex_);
        delays_[key] = ms;
    }
    // The flag changes (a new change number) the next time flags are polled.
    void ChangeFlag(std::int64_t change_number) { flag_change_number_ = change_number; }

    // A client-side configuration for this backend. Periodic delivery is far away, so only Flush(),
    // Destroy() and a consent change send; `mode` is how impressions are recorded.
    split::client_side::Config Config(const std::shared_ptr<Logs>& logs,
                                      split::ImpressionsMode mode = split::ImpressionsMode::kDebug) const {
        split::client_side::Config config;
        config.set_split_proxy(server_.Url());
        config.set_streaming_enabled(false);
        config.set_features_refresh_rate(std::chrono::milliseconds(50));
        config.set_segments_refresh_rate(std::chrono::milliseconds(50));
        config.set_impressions_mode(mode);
        config.set_impressions_refresh_rate(std::chrono::minutes(10));
        config.set_events_push_rate(std::chrono::minutes(10));
        config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
        config.set_logger([logs](split::LogLevel level, const std::string& message) { logs->Add(level, message); });
        return config;
    }

    Posted Posts() const {
        Posted out;
        for (const auto& r : server_.Requests("/testImpressions/bulk")) {
            for (const auto& feature : Json::parse(r.body)) {
                for (const auto& i : feature["i"]) {
                    out.impressions.push_back({feature["f"].get<std::string>(), i["k"].get<std::string>(),
                                               i["t"].get<std::string>(),
                                               i["r"].is_string() ? i["r"].get<std::string>() : ""});
                }
            }
        }
        for (const auto& r : server_.Requests("/events/bulk")) {
            for (const auto& e : Json::parse(r.body)) {
                ++out.events;
                out.event_keys.insert(e["key"].get<std::string>());
            }
        }
        for (const auto& r : server_.Requests("/v1/keys/cs")) {
            const Json body = Json::parse(r.body);
            for (const auto& entry : body["keys"]) {
                for (const auto& f : entry["fs"]) out.unique_keys[entry["k"].get<std::string>()].insert(f);
            }
        }
        for (const auto& r : server_.Requests("/testImpressions/count")) {
            const Json body = Json::parse(r.body);
            for (const auto& c : body["pf"]) {
                out.counts[c["f"].get<std::string>()] += c["rc"].get<std::int64_t>();
            }
        }
        return out;
    }

    std::size_t Requests(const std::string& suffix) const { return server_.Requests(suffix).size(); }
    split_test::MockServer& server() { return server_; }

private:
    split_test::Response Flags(const split_test::Request& r) const {
        const std::int64_t since = std::stoll(r.Param("since"));
        const std::int64_t current = flag_change_number_;
        const Json flags = since < current ? Json::array({VipFlag(current)}) : Json::array();
        return {200, Json{{"ff", {{"d", flags}, {"s", since}, {"t", current}}},
                          {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}
                         .dump()};
    }

    std::atomic<std::int64_t> flag_change_number_{10};
    std::mutex mutex_;
    std::set<std::string> vips_;
    std::map<std::string, int> delays_;
    // Declared last: members are destroyed in reverse order, so the server stops its handler threads
    // before the state the handler reads is destroyed.
    split_test::MockServer server_;
};

// What a key's handlers heard, in order.
struct Heard {
    std::mutex mutex;
    std::vector<std::pair<split::SdkEvent, std::optional<split::EventMetadata>>> events;

    // A handler that records what it hears.
    split::EventHandler Recorder() {
        return [this](split::SdkEvent event, const split::EventMetadata* metadata) {
            std::lock_guard<std::mutex> lock(mutex);
            events.emplace_back(event, metadata ? std::optional<split::EventMetadata>(*metadata) : std::nullopt);
        };
    }
    std::size_t Count(split::SdkEvent event) {
        std::lock_guard<std::mutex> lock(mutex);
        std::size_t n = 0;
        for (const auto& e : events) n += e.first == event ? 1 : 0;
        return n;
    }
    std::size_t Total() {
        std::lock_guard<std::mutex> lock(mutex);
        return events.size();
    }
    std::vector<std::pair<split::SdkEvent, std::optional<split::EventMetadata>>> Snapshot() {
        std::lock_guard<std::mutex> lock(mutex);
        return events;
    }
};

// Collects what the impression listener receives.
struct Listened {
    std::mutex mutex;
    std::vector<split::ImpressionData> data;

    split::ImpressionListener Listener() {
        return [this](const split::ImpressionData& d) {
            std::lock_guard<std::mutex> lock(mutex);
            data.push_back(d);
        };
    }
    std::size_t Count() {
        std::lock_guard<std::mutex> lock(mutex);
        return data.size();
    }
    std::vector<split::ImpressionData> Snapshot() {
        std::lock_guard<std::mutex> lock(mutex);
        return data;
    }
};

}  // namespace split_test::parity

#endif
