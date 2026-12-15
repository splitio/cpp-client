// Live-service check for the client-side SDK. Contacts a real Harness FME environment (staging by
// default) and records real impressions and events for the given device key, so use an approved
// test key and target. The SDK key is read from a protected file and never printed.
//
//   live_check MODE KEY_FILE MATCHING_KEY [ARG...]
//
//   discover   wait for ready, list the flags, evaluate every one
//   evaluate   FLAG=EXPECTED...   fail unless each flag evaluates to the expected treatment
//   watch      SECONDS            print every update and the sync mode as it happens; with
//                                 SPLIT_LIVE_WATCH_FLAG=name also every change of that flag's treatment
//   track      deliver an event and the impressions, wait for the service to accept them
//   rules      evaluate the attribute, semver, whitelist and rule-based-segment flags with inputs chosen to
//              match (and not match); prints "flag|inputs|treatment|expected|label" and fails on a mismatch
//   negative   bad key, unreachable service, wrong host: nothing may throw or hang
//   soak       SECONDS            evaluate and poll for a while, print resident memory and threads
//   outage     SECONDS            evaluate every 250 ms while the network path is cut and restored (see
//                                 tools/live_check/outage.sh); fails on a changed treatment, a slow
//                                 evaluation, an exception or a Flush that overruns
//
// SPLIT_LIVE_ENV=prod switches to the production URLs; the default is staging (split-stage.io).
// SPLIT_LIVE_TIMEOUT_MS sets Config::connection_timeout (1500 is the default, which the SDK raises to 5 s).
// SPLIT_LIVE_PROXY=http://host:port sends every request through that HTTP proxy.
// SPLIT_LIVE_STREAMING=0 turns streaming off. SPLIT_LIVE_POLL_SECONDS sets the polling period.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <split/split.hpp>
#include "split/client_side.hpp"

namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using std::chrono::seconds;

std::string g_secret;  // redacted from every log line
std::mutex g_out;
const Clock::time_point g_start = Clock::now();

long Elapsed() { return static_cast<long>(std::chrono::duration_cast<milliseconds>(Clock::now() - g_start).count()); }

void Say(const std::string& line) {
    std::lock_guard<std::mutex> lock(g_out);
    std::cout << "[" << Elapsed() << " ms] " << line << std::endl;
}

std::string Redact(std::string text) {
    for (size_t at = text.find(g_secret); !g_secret.empty() && at != std::string::npos; at = text.find(g_secret))
        text.replace(at, g_secret.size(), "***");
    return text;
}

bool ReadKey(const char* path, std::string* key) {
    std::ifstream input(path);
    if (!input || !std::getline(input, *key)) return false;
    if (!key->empty() && key->back() == '\r') key->pop_back();
    return !key->empty();
}

split::ServiceUrls Urls() {
    const char* env = std::getenv("SPLIT_LIVE_ENV");
    split::ServiceUrls urls;
    if (env && std::string(env) == "prod") return urls;
    urls.sdk = "https://sdk.split-stage.io/api";
    urls.events = "https://events.split-stage.io/api";
    urls.auth = "https://auth.split-stage.io/api";
    urls.telemetry = "https://telemetry.split-stage.io/api";
    urls.streaming = "https://streaming.split-stage.io";
    return urls;
}

split::Config BaseConfig() {
    split::Config config;
    config.urls = Urls();
    const char* streaming = std::getenv("SPLIT_LIVE_STREAMING");
    config.streaming_enabled = !(streaming && std::string(streaming) == "0");
    if (const char* ms = std::getenv("SPLIT_LIVE_TIMEOUT_MS"))
        config.connection_timeout = std::chrono::milliseconds(std::atoi(ms));
    if (const char* proxy = std::getenv("SPLIT_LIVE_PROXY")) config.proxy = split::ProxyConfig{proxy, std::nullopt, {}};
    if (const char* poll = std::getenv("SPLIT_LIVE_POLL_SECONDS")) {
        config.features_refresh_rate = std::chrono::seconds(std::atoi(poll));
        config.segments_refresh_rate = std::chrono::seconds(std::atoi(poll));
    }
    config.logger = [](split::LogLevel level, const std::string& message) {
        static const char* names[] = {"debug", "info", "warn", "error"};
        Say(std::string("sdk ") + names[static_cast<int>(level)] + ": " + Redact(message));
    };
    return config;
}

const char* ModeName(split::SyncMode mode) {
    switch (mode) {
        case split::SyncMode::kIdle: return "idle";
        case split::SyncMode::kPolling: return "polling";
        case split::SyncMode::kStreaming: return "streaming";
    }
    return "?";
}

void Describe(const split::Factory& factory) {
    const split::Status status = factory.status();
    Say(std::string("status: ready=") + (status.ready ? "yes" : "no") + " mode=" + ModeName(status.mode) +
        " last_flags_sync_ms=" + std::to_string(status.last_flags_sync_ms) +
        " last_segments_sync_ms=" + std::to_string(status.last_segments_sync_ms));
}

std::string Join(const std::vector<std::string>& items) {
    std::string out;
    for (const std::string& item : items) out += (out.empty() ? "" : ",") + item;
    return out;
}

// Creates the factory and waits for ready. Returns false (after saying why) when it cannot.
bool Open(const std::string& key, const std::string& device, const split::Config& config,
          std::optional<split::client_side::SplitFactory>* factory) {
    auto created = split::client_side::SplitFactory::TryCreate(key, device, config);
    if (!created.ok()) {
        Say(std::string("create failed: ") + Redact(created.error->what()));
        return false;
    }
    factory->emplace(*created.value);
    try {
        (*factory)->BlockUntilReady(seconds(30));
    } catch (const split::SdkError& error) {
        Say(std::string("not ready within 30 s: ") + Redact(error.what()));
        return false;
    }
    Say("ready");
    return true;
}

int Discover(split::client_side::SplitFactory& factory, [[maybe_unused]] const std::string& device) {
    Describe(factory);
    const auto views = factory.Manager().Splits();
    Say("flags synchronized: " + std::to_string(views.size()));
    for (const auto& view : views) {
        const auto result = factory.client().GetTreatmentDetails(view.name);
        Say("  " + view.name + " [" + view.traffic_type + (view.killed ? ", killed" : "") +
            "] treatments=" + Join(view.treatments) + " default=" + view.default_treatment + " -> " + result.treatment +
            " (label: " + result.label.value_or("-") + ", cn " + std::to_string(result.change_number.value_or(0)) +
            (result.config ? ", config " + *result.config : "") + ")");
    }
    return views.empty() ? 1 : 0;
}

int Evaluate(split::client_side::SplitFactory& factory, [[maybe_unused]] const std::string& device, int argc, char** argv) {
    int failures = 0;
    int checked = 0;
    for (int i = 4; i < argc; ++i) {
        const std::string arg = argv[i];
        const size_t eq = arg.find('=');
        if (eq == std::string::npos) {
            ++failures;
            Say("FAIL malformed expectation (want FLAG=EXPECTED): " + arg);
            continue;
        }
        ++checked;
        const std::string flag = arg.substr(0, eq), expected = arg.substr(eq + 1);
        const std::string actual = factory.client().GetTreatment(flag);
        const bool ok = actual == expected;
        failures += ok ? 0 : 1;
        Say(std::string(ok ? "PASS " : "FAIL ") + flag + ": expected " + expected + ", got " + actual);
    }
    if (checked == 0) {
        Say("FAIL no FLAG=EXPECTED pairs supplied");
        return 2;
    }
    return failures == 0 ? 0 : 1;
}

struct RuleCase {
    std::string flag;
    std::string inputs;  // printed; also the key the JavaScript check uses for this case
    split::Attributes attributes;
    std::string expected;  // "?" when only agreement with the reference SDK matters
};

std::vector<RuleCase> RuleCases() {
    using V = split::Value;
    const auto list = [](std::vector<std::string> items) { return V(std::move(items)); };
    return {
        {"rsdk_attr", "plan=premium", {{"plan", V(std::string("premium"))}}, "on"},
        {"rsdk_attr", "plan=enterprise", {{"plan", V(std::string("enterprise"))}}, "on"},
        {"rsdk_attr", "plan=free", {{"plan", V(std::string("free"))}}, "off"},
        {"rsdk_attr", "plan=Premium", {{"plan", V(std::string("Premium"))}}, "?"},
        {"rsdk_attr", "age=18", {{"age", V(std::int64_t{18})}}, "on"},
        {"rsdk_attr", "age=17", {{"age", V(std::int64_t{17})}}, "off"},
        {"rsdk_attr", "age=21.5", {{"age", V(21.5)}}, "on"},
        {"rsdk_attr", "age=\"30\"", {{"age", V(std::string("30"))}}, "?"},
        {"rsdk_attr", "none", {}, "off"},
        {"rsdk_attr_misc", "paying=true", {{"paying", V(true)}}, "on"},
        {"rsdk_attr_misc", "paying=false", {{"paying", V(false)}}, "off"},
        {"rsdk_attr_misc", "paying=\"true\"", {{"paying", V(std::string("true"))}}, "?"},
        {"rsdk_attr_misc", "signup=1800000000000", {{"signup", V(std::int64_t{1800000000000})}}, "on"},
        {"rsdk_attr_misc", "signup=1700000000000", {{"signup", V(std::int64_t{1700000000000})}}, "off"},
        {"rsdk_attr_misc", "roles=[admin]", {{"roles", list({"admin"})}}, "on"},
        {"rsdk_attr_misc", "roles=[dev,ops]", {{"roles", list({"dev", "ops"})}}, "on"},
        {"rsdk_attr_misc", "roles=[dev]", {{"roles", list({"dev"})}}, "off"},
        {"rsdk_semver", "app_version=2.1.0", {{"app_version", V(std::string("2.1.0"))}}, "on"},
        {"rsdk_semver", "app_version=2.10.0", {{"app_version", V(std::string("2.10.0"))}}, "on"},
        {"rsdk_semver", "app_version=3.0.0-beta", {{"app_version", V(std::string("3.0.0-beta"))}}, "on"},
        {"rsdk_semver", "app_version=2.1.0-rc1", {{"app_version", V(std::string("2.1.0-rc1"))}}, "off"},
        {"rsdk_semver", "app_version=2.0.9", {{"app_version", V(std::string("2.0.9"))}}, "off"},
        {"rsdk_semver", "app_version=not-a-version", {{"app_version", V(std::string("not-a-version"))}}, "off"},
        {"rsdk_rbs", "country=FR", {{"country", V(std::string("FR"))}}, "on"},
        {"rsdk_rbs", "country=DE", {{"country", V(std::string("DE"))}}, "on"},
        {"rsdk_rbs", "country=US", {{"country", V(std::string("US"))}}, "off"},
        {"rsdk_rbs", "country=fr", {{"country", V(std::string("fr"))}}, "?"},
        {"rsdk_rbs", "none", {}, "off"},
    };
}

// Run with a device key that is not whitelisted and not in any segment, then with "mayank".
int Rules(split::client_side::SplitFactory& factory, const std::string& device) {
    int failures = 0;
    for (const RuleCase& rule : RuleCases()) {
        const auto details = factory.client().GetTreatmentDetails(rule.flag, &rule.attributes);
        const std::string& actual = details.treatment;
        const bool ok = rule.expected == "?" || actual == rule.expected;
        failures += ok ? 0 : 1;
        std::cout << (ok ? "" : "MISMATCH ") << rule.flag << "|" << rule.inputs << "|" << actual << "|" << rule.expected
                  << "|" << details.label.value_or("-") << std::endl;
    }
    const std::string whitelisted = factory.client().GetTreatment("rsdk_whitelist");
    const std::string want = device == "mayank" ? "on" : "off";
    failures += whitelisted == want ? 0 : 1;
    std::cout << (whitelisted == want ? "" : "MISMATCH ") << "rsdk_whitelist|key=" << device << "|" << whitelisted
              << "|" << want << std::endl;
    return failures == 0 ? 0 : 1;
}

int Watch(split::client_side::SplitFactory& factory, [[maybe_unused]] const std::string& device, int argc, char** argv) {
    const int duration = argc > 4 ? std::atoi(argv[4]) : 120;
    const char* flag = std::getenv("SPLIT_LIVE_WATCH_FLAG");
    factory.client().On(split::SdkEvent::kSdkUpdate, [](split::SdkEvent, const split::EventMetadata* metadata) {
        std::string names;
        for (const auto& name : metadata->names) names += (names.empty() ? "" : ",") + name;
        Say(std::string("UPDATE ") +
            (metadata->type == split::EventMetadata::Type::kFlagUpdate ? "flags: " : "segments: ") + names);
    });
    Say("watching for " + std::to_string(duration) + " s; change something in the staging UI now");
    split::SyncMode last = factory.status().mode;
    std::string treatment = flag ? factory.client().GetTreatment(flag) : "";
    Say(std::string("mode: ") + ModeName(last));
    if (flag) Say(std::string(flag) + " = " + treatment);
    for (int i = 0; i < duration * 5; ++i) {
        std::this_thread::sleep_for(milliseconds(200));
        const split::SyncMode mode = factory.status().mode;
        if (mode != last) Say(std::string("mode: ") + ModeName(mode));
        last = mode;
        if (!flag) continue;
        const std::string now = factory.client().GetTreatment(flag);
        if (now != treatment) Say(std::string(flag) + " changed: " + treatment + " -> " + now);
        treatment = now;
    }
    return 0;
}

int Track(split::client_side::SplitFactory& factory, const std::string& device) {
    const auto client = factory.client();
    const auto views = factory.Manager().Splits();
    for (const auto& view : views) client.GetTreatment(view.name);
    const std::string traffic = views.empty() ? "user" : views.front().traffic_type;
    const bool queued = client.Track(traffic, "cpp_sdk_live_check", 1.0);
    Say(std::string("Track queued: ") + (queued ? "yes" : "no") + " (traffic type " + traffic + ")");
    const bool delivered = client.Flush(seconds(15));
    Say(std::string("Flush delivered everything: ") + (delivered ? "yes" : "no"));
    Say("check the staging UI for event cpp_sdk_live_check and impressions of key " + device);
    return queued && delivered ? 0 : 1;
}

int Negative(const std::string& key, const std::string& device) {
    int failures = 0;
    const auto expect = [&](const char* name, bool ok) {
        Say(std::string(ok ? "PASS " : "FAIL ") + name);
        failures += ok ? 0 : 1;
    };
    {
        auto result = split::client_side::SplitFactory::TryCreate("", device, BaseConfig());
        expect("empty key is an error value", !result.ok());
    }
    {
        auto result = split::client_side::SplitFactory::TryCreate(key, "", BaseConfig());
        expect("empty device key is an error value", !result.ok());
    }
    {  // a wrong key is rejected by the service; the SDK must stay quiet, usable and non-blocking
        auto config = BaseConfig();
        config.retry_enabled = false;
        auto result = split::client_side::SplitFactory::TryCreate("0000000000000000000000000000000000bad", device, config);
        bool threw = false, ready = true;
        const auto begin = Clock::now();
        if (result.ok()) {
            try {
                result.value->BlockUntilReady(seconds(8));
            } catch (const split::SdkError&) {
                ready = false;
            } catch (...) {
                threw = true;
            }
            const std::string treatment = result.value->client().GetTreatment("any_flag");
            expect("bad key evaluates to control", treatment == "control");
            result.value->Destroy();
        }
        expect("bad key never becomes ready and nothing else throws", !ready && !threw);
        expect("bad key returns within 20 s", Clock::now() - begin < seconds(20));
    }
    {  // nothing listens on port 1: waits time out, evaluation answers at once
        auto config = BaseConfig();
        config.urls = split::ServiceUrls::FromSplitProxy("http://127.0.0.1:1");
        auto result = split::client_side::SplitFactory::TryCreate(key, device, config);
        bool timed_out = false;
        if (result.ok()) {
            try {
                result.value->BlockUntilReady(seconds(3));
            } catch (const split::SdkError& error) {
                timed_out = error.kind() == split::SdkError::Kind::kTimeout;
            }
            const auto begin = Clock::now();
            const std::string treatment = result.value->client().GetTreatment("any_flag");
            expect("unreachable service: evaluation is control and instant",
                   treatment == "control" && Clock::now() - begin < milliseconds(200));
            result.value->Destroy();
        }
        expect("unreachable service: wait times out with kTimeout", timed_out);
    }
    return failures == 0 ? 0 : 1;
}

std::string Rss() {
    std::ifstream status("/proc/self/status");
    std::string line, rss = "n/a", threads = "n/a";
    while (std::getline(status, line)) {
        if (line.rfind("VmRSS:", 0) == 0) rss = line.substr(6);
        if (line.rfind("Threads:", 0) == 0) threads = line.substr(8);
    }
    return "rss" + rss + " threads" + threads;
}

int Soak(split::client_side::SplitFactory& factory, [[maybe_unused]] const std::string& device, int argc, char** argv) {
    const int duration = argc > 4 ? std::atoi(argv[4]) : 600;
    const auto views = factory.Manager().Splits();
    std::atomic<long> evaluations{0};
    std::atomic<bool> stop{false};
    std::thread worker([&] {
        while (!stop) {
            for (const auto& view : views) {
                factory.client().GetTreatment(view.name);
                ++evaluations;
            }
            std::this_thread::sleep_for(milliseconds(50));
        }
    });
    for (int elapsed = 0; elapsed < duration; elapsed += 30) {
        std::this_thread::sleep_for(seconds(30));
        Say("evaluations=" + std::to_string(evaluations.load()) + " " + Rss() +
            " mode=" + ModeName(factory.status().mode));
    }
    stop = true;
    worker.join();
    return 0;
}

// Evaluates all the time while something else (tools/live_check/outage.sh) cuts and restores the network path
// to the real service. Tests what a device sees: evaluation must stay instant and unchanged, Flush must not
// hang, and the SDK must recover on its own. Starts the factory without waiting, so a cold start during an
// outage is covered too.
int Outage(const std::string& key, const std::string& device, int argc, char** argv) {
    const int duration = argc > 4 ? std::atoi(argv[4]) : 240;
    auto created = split::client_side::SplitFactory::TryCreate(key, device, BaseConfig());
    if (!created.ok()) {
        Say(std::string("create failed: ") + Redact(created.error->what()));
        return 1;
    }
    std::optional<split::client_side::SplitFactory> factory;
    factory.emplace(*created.value);
    const auto client = factory->client();

    std::atomic<bool> stop{false};
    std::atomic<long> flush_overruns{0}, flushes{0}, flush_failures{0};
    std::thread tracker([&] {  // Track and Flush every 15 s: during an outage Flush must return in time
        for (int round = 0; !stop; ++round) {
            for (int i = 0; i < 60 && !stop; ++i) std::this_thread::sleep_for(milliseconds(250));
            if (stop) break;
            const auto begin = Clock::now();
            client.Track("user", "cpp_sdk_outage_check", 1.0);
            const bool delivered = client.Flush(seconds(5));
            const long took = static_cast<long>(std::chrono::duration_cast<milliseconds>(Clock::now() - begin).count());
            ++flushes;
            flush_failures += delivered ? 0 : 1;
            flush_overruns += took > 7000 ? 1 : 0;
            Say("Flush: " + std::string(delivered ? "delivered" : "not delivered") + " in " + std::to_string(took) +
                " ms");
        }
    });

    std::map<std::string, std::string> baseline;
    long evaluations = 0, mismatches = 0, exceptions = 0, slow = 0, max_eval_us = 0, ready_ms = -1;
    int ready_changes = 0;
    bool was_ready = false;
    split::SyncMode last_mode = split::SyncMode::kIdle;
    Say("outage run for " + std::to_string(duration) + " s");
    const auto end = Clock::now() + seconds(duration);
    long next_beat = 0;
    while (Clock::now() < end) {
        try {
            const split::Status status = factory->status();
            if (status.ready != was_ready || status.mode != last_mode) {
                Say(std::string("status: ready=") + (status.ready ? "yes" : "no") + " mode=" + ModeName(status.mode));
                if (status.ready != was_ready) ++ready_changes;
                was_ready = status.ready;
                last_mode = status.mode;
            }
            if (status.ready && baseline.empty()) {
                ready_ms = Elapsed();
                for (const auto& view : factory->Manager().Splits())
                    baseline[view.name] = client.GetTreatment(view.name);
                Say("ready after " + std::to_string(ready_ms) + " ms; baseline of " + std::to_string(baseline.size()) +
                    " flags taken");
            }
            const auto begin = Clock::now();
            if (baseline.empty()) {  // not ready yet: control, at once
                if (client.GetTreatment("any_flag") != "control") ++mismatches;
                ++evaluations;
            } else {
                for (const auto& [flag, expected] : baseline) {
                    if (client.GetTreatment(flag) != expected) {
                        ++mismatches;
                        Say("CHANGED " + flag + ": expected " + expected);
                    }
                    ++evaluations;
                }
            }
            const long us =
                static_cast<long>(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - begin).count());
            max_eval_us = std::max(max_eval_us, us);
            if (us > 200000) ++slow;
            if (Elapsed() >= next_beat) {
                next_beat = Elapsed() + 10000;
                Say("beat: ready=" + std::string(status.ready ? "yes" : "no") + " mode=" + ModeName(status.mode) +
                    " evaluations=" + std::to_string(evaluations) + " max_pass_us=" + std::to_string(max_eval_us) +
                    " last_flags_sync_ms=" + std::to_string(status.last_flags_sync_ms));
            }
        } catch (const std::exception& error) {
            ++exceptions;
            Say(std::string("EXCEPTION ") + Redact(error.what()));
        }
        std::this_thread::sleep_for(milliseconds(250));
    }
    stop = true;
    tracker.join();
    const split::Status last = factory->status();
    const auto destroy_begin = Clock::now();
    factory->Destroy();
    const long destroy_ms =
        static_cast<long>(std::chrono::duration_cast<milliseconds>(Clock::now() - destroy_begin).count());

    Say("summary: ready_first_at_ms=" + std::to_string(ready_ms) + " ready_changes=" + std::to_string(ready_changes) +
        " final_ready=" + (last.ready ? "yes" : "no") + " final_mode=" + ModeName(last.mode) +
        " evaluations=" + std::to_string(evaluations) + " changed_or_wrong=" + std::to_string(mismatches) +
        " max_pass_us=" + std::to_string(max_eval_us) + " slow_passes=" + std::to_string(slow) +
        " exceptions=" + std::to_string(exceptions) + " flushes=" + std::to_string(flushes.load()) +
        " flush_not_delivered=" + std::to_string(flush_failures.load()) +
        " flush_overruns=" + std::to_string(flush_overruns.load()) + " destroy_ms=" + std::to_string(destroy_ms));
    const bool ok =
        mismatches == 0 && slow == 0 && exceptions == 0 && flush_overruns == 0 && destroy_ms < 6000 && last.ready;
    return ok ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "usage: live_check discover|evaluate|watch|track|negative|soak KEY_FILE MATCHING_KEY [ARG...]\n";
        return 2;
    }
    const std::string mode = argv[1], device = argv[3];
    if (!ReadKey(argv[2], &g_secret)) {
        std::cerr << "cannot read the SDK key file\n";
        return 2;
    }
    try {
        Say("environment: " + std::string(Urls().sdk.find("split-stage") != std::string::npos ? "staging" : "prod") +
            ", streaming " + (BaseConfig().streaming_enabled ? "on" : "off"));
        if (mode == "negative") return Negative(g_secret, device);
        if (mode == "outage") return Outage(g_secret, device, argc, argv);
        std::optional<split::client_side::SplitFactory> factory;
        if (!Open(g_secret, device, BaseConfig(), &factory)) return 1;
        int code = 2;
        if (mode == "discover") code = Discover(*factory, device);
        if (mode == "evaluate") code = Evaluate(*factory, device, argc, argv);
        if (mode == "rules") code = Rules(*factory, device);
        if (mode == "watch") code = Watch(*factory, device, argc, argv);
        if (mode == "track") code = Track(*factory, device);
        if (mode == "soak") code = Soak(*factory, device, argc, argv);
        factory->Destroy();
        return code;
    } catch (const std::exception& error) {
        Say(std::string("unexpected exception: ") + Redact(error.what()));
        return 1;
    }
}
