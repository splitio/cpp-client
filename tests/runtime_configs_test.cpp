// The Harness Configs engine on its own, below the public client: how it copes with a service that
// fails, sends bad data or is not there, and how it queues, sends, re-queues and drops impressions.
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "core/json.hpp"
#include "mock_server.hpp"
#include "server_config.hpp"
#include "server_side/configs_runtime.hpp"

using namespace std::chrono_literals;
using namespace split::runtime;
using split::core::Json;

namespace {

Json PlainConfig(const std::string& name = "plain") {
    return {{"identifier", name},
            {"type", "standard"},
            {"changeNumber", 5},
            {"variants", {{"silver", {{"limit", 10}}}, {"gold", {{"limit", 100}}}}},
            {"targeting",
             {{"seed", 123},
              {"default", "silver"},
              {"conditions",
               Json::array({Json{
                   {"type", "ROLLOUT"},
                   {"label", "everyone"},
                   {"matchers", Json::array({Json{{"type", "ALL_KEYS"}, {"negate", false}, {"data", Json::object()}}})},
                   {"partitions", Json::array({Json{{"variant", "gold"}, {"size", 100}}})}}})}}}};
}

Json SegmentConfig() {
    Json config = PlainConfig("seg");
    config["targeting"]["conditions"][0]["matchers"][0] = {
        {"type", "IN_SEGMENT"}, {"negate", false}, {"data", {{"value", "beta"}}}};
    return config;
}

std::string Page(std::int64_t since, std::int64_t till, std::vector<Json> updated,
                 std::vector<std::string> removed = {}) {
    return Json{{"configs", {{"since", since}, {"till", till}, {"updated", Json(updated)}, {"removed", Json(removed)}}}}
        .dump();
}

split::core::Impression Imp(const std::string& key) {
    split::core::Impression impression;
    impression.key_name = key;
    impression.feature = "plain";
    impression.treatment = "gold";
    impression.label = "everyone";
    impression.change_number = 5;
    impression.time = 1700000000000;
    impression.entity_type = "config";
    return impression;
}

std::vector<split::core::Impression> Imps(const std::vector<std::string>& keys) {
    std::vector<split::core::Impression> out;
    for (const auto& key : keys) out.push_back(Imp(key));
    return out;
}

template <typename F>
bool WaitUntil(F ready, std::chrono::milliseconds timeout = 5s) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (ready()) return true;
        std::this_thread::sleep_for(10ms);
    }
    return ready();
}

struct Logs {
    std::mutex mutex;
    std::vector<std::string> lines;
    bool Contains(const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& line : lines) {
            if (line.find(text) != std::string::npos) return true;
        }
        return false;
    }
};

RuntimeConfig MakeConfig(const std::shared_ptr<Logs>& logs) {
    RuntimeConfig config = ServerRuntimeConfig("test-sdk-key-1234");
    config.machine_ip = "10.0.0.1";
    config.machine_name = "test-host";
    config.connect_timeout = 300ms;
    config.read_timeout = 1000ms;
    config.logger = Logger([logs](LogLevel, const std::string& message) {
        std::lock_guard<std::mutex> lock(logs->mutex);
        logs->lines.push_back(message);
    });
    return config;
}

ConfigsRuntimeOptions MakeOptions(const std::string& configs_url, const std::string& events_url) {
    ConfigsRuntimeOptions options;
    options.configs_url = configs_url;
    options.events_url = events_url;
    options.poll_interval = 50ms;
    options.impressions_interval = 1h;
    options.flush_timeout = 300ms;
    return options;
}

// What the fake service does: serves `configs` (one page, then "nothing new") and answers impressions
// with `impressions_status`, remembering what it was sent.
struct Service {
    std::vector<Json> configs;
    std::atomic<int> config_status{200};
    std::atomic<bool> config_garbage{false};
    std::atomic<int> impressions_status{200};
    std::atomic<int> impressions_delay_ms{0};
    std::unique_ptr<split_test::MockServer> server;

    explicit Service(std::vector<Json> served) : configs(std::move(served)) {
        server = std::make_unique<split_test::MockServer>([this](const split_test::Request& r) {
            if (r.path == "/v1/configs") {
                if (config_status != 200) return split_test::Response(config_status, "{}");
                if (config_garbage) return split_test::Response(200, "<html>portal</html>");
                const bool first = r.Param("since") == "-1";
                return split_test::Response(200, first ? Page(-1, 10, configs) : Page(10, 10, {}));
            }
            if (r.path == "/testImpressions/bulk") {
                if (impressions_delay_ms > 0)
                    std::this_thread::sleep_for(std::chrono::milliseconds(impressions_delay_ms));
                return split_test::Response(impressions_status, "");
            }
            return split_test::Response(200);
        });
    }

    std::string Url() const { return server->Url(); }

    // Keys of the impressions that arrived with a 2xx answer, in order.
    std::vector<std::string> AcceptedKeys() const {
        std::vector<std::string> keys;
        for (const auto& request : server->Requests("/testImpressions/bulk")) {
            const Json body = Json::parse(request.body, nullptr, false);
            if (!body.is_array()) continue;
            for (const auto& feature : body) {
                for (const auto& impression : feature["i"]) keys.push_back(impression["k"].get<std::string>());
            }
        }
        return keys;
    }
};

}  // namespace

SPLIT_TEST(configs_runtime_becomes_ready_and_serves_the_configs) {
    Service service(std::vector<Json>{PlainConfig()});
    auto logs = std::make_shared<Logs>();
    ConfigsRuntime runtime(MakeConfig(logs), MakeOptions(service.Url(), service.Url()));
    CHECK(runtime.WaitReady(5s));
    CHECK(runtime.IsReady());
    CHECK(runtime.snapshot()->flag("plain") != nullptr);
    CHECK(runtime.status().mode == SyncMode::kPolling);
    CHECK(!runtime.IsStopped());
    runtime.stop();
    runtime.stop();
    CHECK(runtime.IsStopped());
    CHECK(runtime.status().mode == SyncMode::kIdle);
}

SPLIT_TEST(configs_runtime_retries_until_the_service_answers) {
    Service service(std::vector<Json>{PlainConfig()});
    service.config_status = 500;
    auto logs = std::make_shared<Logs>();
    ConfigsRuntime runtime(MakeConfig(logs), MakeOptions(service.Url(), service.Url()));
    CHECK(WaitUntil([&] { return logs->Contains("error fetching configs"); }));
    CHECK(!runtime.IsReady());

    service.config_status = 200;
    service.config_garbage = true;
    CHECK(WaitUntil([&] { return logs->Contains("the configs response is not valid"); }));
    CHECK(!runtime.IsReady());

    service.config_garbage = false;
    CHECK(runtime.WaitReady(5s));
    CHECK(runtime.snapshot()->flag("plain") != nullptr);
}

SPLIT_TEST(configs_runtime_reports_a_service_that_is_not_there) {
    auto logs = std::make_shared<Logs>();
    ConfigsRuntime runtime(MakeConfig(logs), MakeOptions("http://127.0.0.1:1", "http://127.0.0.1:1"));
    CHECK(WaitUntil([&] { return logs->Contains("error fetching configs"); }));
    CHECK(!runtime.IsReady());
    runtime.stop();
}

SPLIT_TEST(configs_runtime_skips_a_bad_config_and_warns_about_unsupported_rules) {
    Json nameless = PlainConfig();
    nameless["identifier"] = "";
    Service service(std::vector<Json>{nameless, SegmentConfig(), PlainConfig()});
    auto logs = std::make_shared<Logs>();
    ConfigsRuntime runtime(MakeConfig(logs), MakeOptions(service.Url(), service.Url()));
    CHECK(runtime.WaitReady(5s));
    CHECK(logs->Contains("skipping a config that cannot be used"));
    CHECK(logs->Contains("uses a targeting rule this SDK does not support"));
    CHECK(runtime.snapshot()->flag("plain") != nullptr);
    CHECK(runtime.snapshot()->flag("seg") != nullptr);
    CHECK_EQ(runtime.snapshot()->FlagCount(), std::size_t{2});
}

SPLIT_TEST(configs_runtime_sends_queued_impressions_when_flushed) {
    Service service(std::vector<Json>{PlainConfig()});
    auto logs = std::make_shared<Logs>();
    ConfigsRuntime runtime(MakeConfig(logs), MakeOptions(service.Url(), service.Url()));
    CHECK(runtime.Flush(1s));  // nothing queued
    runtime.Record(Imps({"a", "b", "c"}));
    CHECK(runtime.Flush(5s));
    CHECK(service.AcceptedKeys() == (std::vector<std::string>{"a", "b", "c"}));
    runtime.stop();
}

SPLIT_TEST(configs_runtime_sends_in_bulk_sized_batches_from_its_own_thread) {
    Service service(std::vector<Json>{PlainConfig()});
    auto logs = std::make_shared<Logs>();
    ConfigsRuntimeOptions options = MakeOptions(service.Url(), service.Url());
    options.impressions_interval = 20ms;
    options.impressions_bulk_size = 2;
    ConfigsRuntime runtime(MakeConfig(logs), options);
    runtime.Record(Imps({"1", "2", "3", "4", "5"}));
    CHECK(WaitUntil([&] { return service.AcceptedKeys().size() == 5; }));
    CHECK(service.AcceptedKeys() == (std::vector<std::string>{"1", "2", "3", "4", "5"}));
    CHECK_EQ(service.server->Requests("/testImpressions/bulk").size(), std::size_t{3});
}

SPLIT_TEST(configs_runtime_drops_impressions_beyond_the_queue_size_and_warns_once) {
    Service service(std::vector<Json>{PlainConfig()});
    auto logs = std::make_shared<Logs>();
    ConfigsRuntimeOptions options = MakeOptions(service.Url(), service.Url());
    options.impressions_queue_size = 2;
    ConfigsRuntime runtime(MakeConfig(logs), options);
    runtime.Record(Imps({"a", "b", "c", "d", "e"}));
    CHECK(logs->Contains("the impressions queue is full"));
    std::size_t warnings = 0;
    {
        std::lock_guard<std::mutex> lock(logs->mutex);
        for (const auto& line : logs->lines) warnings += line.find("queue is full") != std::string::npos ? 1 : 0;
    }
    CHECK_EQ(warnings, std::size_t{1});
    CHECK(runtime.Flush(5s));
    CHECK(service.AcceptedKeys() == (std::vector<std::string>{"a", "b"}));
    // Room again, so the next overflow warns again.
    runtime.Record(Imps({"f", "g", "h"}));
    CHECK(runtime.Flush(5s));
    CHECK(service.AcceptedKeys() == (std::vector<std::string>{"a", "b", "f", "g"}));
}

SPLIT_TEST(configs_runtime_keeps_impressions_the_service_refused_and_sends_them_later) {
    Service service(std::vector<Json>{PlainConfig()});
    service.impressions_status = 500;
    auto logs = std::make_shared<Logs>();
    ConfigsRuntime runtime(MakeConfig(logs), MakeOptions(service.Url(), service.Url()));
    runtime.Record(Imps({"a", "b"}));
    CHECK(!runtime.Flush(2s));
    CHECK(logs->Contains("error sending impressions: HTTP 500"));
    CHECK(service.AcceptedKeys().size() == 2);  // the bodies that arrived, whatever the answer

    service.impressions_status = 200;
    CHECK(runtime.Flush(5s));
    CHECK(service.AcceptedKeys() == (std::vector<std::string>{"a", "b", "a", "b"}));
}

SPLIT_TEST(configs_runtime_requeue_stays_within_the_queue_size) {
    Service service(std::vector<Json>{PlainConfig()});
    service.impressions_status = 500;
    service.impressions_delay_ms = 300;
    auto logs = std::make_shared<Logs>();
    ConfigsRuntimeOptions options = MakeOptions(service.Url(), service.Url());
    options.impressions_queue_size = 3;
    ConfigsRuntime runtime(MakeConfig(logs), options);
    runtime.Record(Imps({"a", "b", "c"}));
    bool flushed = true;
    std::thread flusher([&] { flushed = runtime.Flush(2s); });
    // While the refused batch is on the wire, the queue fills again.
    CHECK(WaitUntil([&] { return !service.server->Requests("/testImpressions/bulk").empty(); }));
    runtime.Record(Imps({"x", "y"}));
    flusher.join();
    CHECK(!flushed);

    service.impressions_status = 200;
    service.impressions_delay_ms = 0;
    const std::size_t before = service.AcceptedKeys().size();
    CHECK(runtime.Flush(5s));
    const auto keys = service.AcceptedKeys();
    // One of the three refused impressions fits back in front of the two newer ones.
    CHECK(std::vector<std::string>(keys.begin() + static_cast<std::ptrdiff_t>(before), keys.end()) ==
          (std::vector<std::string>{"a", "x", "y"}));
}

SPLIT_TEST(configs_runtime_reports_a_failed_send_and_gives_up_on_stop) {
    Service service(std::vector<Json>{PlainConfig()});
    auto logs = std::make_shared<Logs>();
    ConfigsRuntime runtime(MakeConfig(logs), MakeOptions(service.Url(), "http://127.0.0.1:1"));
    CHECK(runtime.WaitReady(5s));
    runtime.Record(Imps({"a"}));
    CHECK(!runtime.Flush(1s));
    CHECK(logs->Contains("error sending impressions"));
    runtime.stop();
    CHECK(logs->Contains("some impressions could not be sent before stopping"));
}

SPLIT_TEST(configs_runtime_flush_with_no_time_left_returns_without_sending) {
    Service service(std::vector<Json>{PlainConfig()});
    auto logs = std::make_shared<Logs>();
    ConfigsRuntime runtime(MakeConfig(logs), MakeOptions(service.Url(), service.Url()));
    runtime.Record(Imps({"a"}));
    CHECK(!runtime.Flush(0ms));
    CHECK(service.AcceptedKeys().empty());
    CHECK(runtime.Flush(5s));
}
