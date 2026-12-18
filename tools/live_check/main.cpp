// Live-service check for the client-side SDK. Contacts a real Harness FME environment (staging by
// default) and records real impressions and events for the given device key, so use an approved
// test key and target. The SDK key is read from a protected file and never printed.
//
//   live_check MODE KEY_FILE MATCHING_KEY [ARG...]
//
//   discover   wait for ready, list the flags, evaluate every one
//   evaluate   FLAG=EXPECTED...   fail unless each flag evaluates to the expected treatment
//   watch      SECONDS            print every update and the sync mode as it happens; with
//                                 SPLIT_LIVE_WATCH_FLAG=a,b also every change of those flags' treatments
//   multikey   several keys on one factory: per-key readiness, memberships, whitelist and config
//   track      deliver an event and the impressions, wait for the service to accept them
//   rules      evaluate the attribute, semver, whitelist and rule-based-segment flags with inputs chosen to
//              match (and not match); prints "flag|inputs|treatment|expected|label" and fails on a mismatch
//   validate   bad keys, flag names, event types, traffic types and properties: each call must return the safe
//              value, log the documented message and record no impression (Rust plan V-*, T-*)
//   impressions SCENARIO   debug|optimized|none|nolabels|labels|props|interval|bulk|count100|disabled: evaluate
//              with that impressions setup and print what the listener saw (send SPLIT_LIVE_EVENTS_URL to
//              tools/live_check/events_tap.py to see what reaches the service)
//   parity     OUTFILE [KEYS]   evaluate parity-key-1..KEYS with six attribute sets over every flag and write
//              key|attributes|flag|treatment|config|label|changeNumber, the format of the Dart reference
//              (use SPLIT_LIVE_STREAMING=0 and point SPLIT_LIVE_EVENTS_URL/TELEMETRY_URL at a closed port)
//   flagsets   flag sets: the by-set evaluation calls, set-name validation and the sync filter (flag_filter)
//   events SCENARIO   interval|destroy|queue|impqueue: when events and impressions are delivered, and what happens
//              when a queue is full (watch the service side with tools/live_check/events_tap.py on both the
//              events and the telemetry URL)
//   network KIND ARGS... ready|notready   one network setup, and whether the SDK may become ready with it:
//              proxy PORT basic USER PASSWORD | proxy PORT bearer TOKEN | proxy PORT none (tools/live_check/
//              auth_proxy.py), pin PIN (sha256//... for the staging SDK host), ca PEM_FILE (the only trusted CA),
//              sinks (events and telemetry URLs from the environment point at dead or silent servers)
//   negative   bad key, unreachable service, wrong host: nothing may throw or hang
//   soak       SECONDS            evaluate and poll for a while, print resident memory and threads
//   outage     SECONDS            evaluate every 250 ms while the network path is cut and restored (see
//                                 tools/live_check/outage.sh); fails on a changed treatment, a slow
//                                 evaluation, an exception or a Flush that overruns
//
// SPLIT_LIVE_ENV=prod switches to the production URLs; the default is staging (split-stage.io).
// SPLIT_LIVE_TIMEOUT_MS sets Config::connection_timeout (the default is 5000).
// SPLIT_LIVE_PROXY=http://host:port sends every request through that HTTP proxy.
// SPLIT_LIVE_{SDK,EVENTS,AUTH,TELEMETRY,STREAMING}_URL replace one staging URL (fallback tests).
// SPLIT_LIVE_STREAMING=0 turns streaming off. SPLIT_LIVE_POLL_SECONDS sets the polling period.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <limits>
#include <fstream>
#include <iostream>
#include <map>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "split/client_side.hpp"

namespace {
// True when `target` (a factory or a client) became ready within `timeout`, using the nonblocking client API.
template <typename Target>
bool Ready(const Target& target, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!target.IsReady()) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            std::cerr << "live_check: readiness timed out after " << timeout.count() << " ms\n";
            return false;
        }
        std::this_thread::sleep_for(std::min(std::chrono::milliseconds(10),
                                            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)));
    }
    return true;
}
}  // namespace

namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using std::chrono::seconds;

std::string g_secret;  // redacted from every log line
std::mutex g_out;
// SDK log lines and impressions are retained only by the modes that assert on them.
std::mutex g_seen;
std::vector<std::pair<split::LogLevel, std::string>> g_logs;
std::vector<split::ImpressionData> g_impressions;
bool g_capture_logs = false;
// Only the modes that assert on impressions keep them: a long soak must not grow with every evaluation.
bool g_capture_impressions = false;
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

// Points `config` at staging unless SPLIT_LIVE_ENV=prod; the library's defaults are the production URLs.
void SetUrls(split::client_side::Config& config) {
    const char* env = std::getenv("SPLIT_LIVE_ENV");
    if (env && std::string(env) == "prod") return;
    const auto from_env = [](const char* name, const char* fallback) {
        const char* v = std::getenv(name);
        return std::string(v ? v : fallback);
    };
    // Point one service somewhere else to test the fallbacks (for example an unreachable streaming host).
    config.set_sdk_url(from_env("SPLIT_LIVE_SDK_URL", "https://sdk.split-stage.io/api"));
    config.set_events_url(from_env("SPLIT_LIVE_EVENTS_URL", "https://events.split-stage.io/api"));
    config.set_auth_url(from_env("SPLIT_LIVE_AUTH_URL", "https://auth.split-stage.io/api"));
    config.set_telemetry_url(from_env("SPLIT_LIVE_TELEMETRY_URL", "https://telemetry.split-stage.io/api"));
    config.set_streaming_url(from_env("SPLIT_LIVE_STREAMING_URL", "https://streaming.split-stage.io"));
}

split::client_side::Config BaseConfig() {
    split::client_side::Config config;
    SetUrls(config);
    const char* streaming = std::getenv("SPLIT_LIVE_STREAMING");
    config.set_streaming_enabled(!(streaming && std::string(streaming) == "0"));
    if (const char* ms = std::getenv("SPLIT_LIVE_TIMEOUT_MS"))
        config.set_connection_timeout(std::chrono::milliseconds(std::atoi(ms)));
    if (const char* proxy = std::getenv("SPLIT_LIVE_PROXY")) config.set_proxy(proxy);
    if (const char* poll = std::getenv("SPLIT_LIVE_POLL_SECONDS")) {
        config.set_features_refresh_rate(std::chrono::seconds(std::atoi(poll)));
        config.set_segments_refresh_rate(std::chrono::seconds(std::atoi(poll)));
    }
    config.set_logger([](split::LogLevel level, const std::string& message) {
        static const char* names[] = {"debug", "info", "warn", "error"};
        if (g_capture_logs) {
            std::lock_guard<std::mutex> lock(g_seen);
            g_logs.emplace_back(level, message);
        }
        Say(std::string("sdk ") + names[static_cast<int>(level)] + ": " + Redact(message));
    });
    config.set_impression_listener([](const split::ImpressionData& data) {
        std::lock_guard<std::mutex> lock(g_seen);
        if (!g_capture_impressions) return;
        g_impressions.push_back(data);
    });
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
bool Open(const std::string& key, const std::string& device, const split::client_side::Config& config,
          std::optional<split::client_side::SplitFactory>* factory) {
    auto created = split::client_side::SplitFactory::TryCreate(key, device, config);
    if (!created.ok()) {
        Say(std::string("create failed: ") + Redact(created.error->what()));
        return false;
    }
    factory->emplace(*created.value);
    try {
        if (!Ready(**factory, seconds(30))) return false;
    } catch (const split::SdkError& error) {
        Say(std::string("not ready within 30 s: ") + Redact(error.what()));
        return false;
    }
    Say("ready");
    return true;
}

int Discover(split::client_side::SplitFactory& factory, [[maybe_unused]] const std::string& device) {
    Describe(factory);
    const auto views = factory.manager().Splits();
    Say("flags synchronized: " + std::to_string(views.size()));
    for (const auto& view : views) {
        const auto result = split::detail::DetailsAccess::Get(factory.client(), view.name);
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
        const auto details = split::detail::DetailsAccess::Get(factory.client(), rule.flag, &rule.attributes);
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
    // SPLIT_LIVE_WATCH_FLAG is one flag name or a comma-separated list.
    std::vector<std::string> flags;
    if (const char* list = std::getenv("SPLIT_LIVE_WATCH_FLAG")) {
        std::string rest = list;
        for (size_t at; !rest.empty(); rest = at == std::string::npos ? "" : rest.substr(at + 1)) {
            at = rest.find(',');
            const std::string name = rest.substr(0, at);
            if (!name.empty()) flags.push_back(name);
        }
    }
    factory.client().On(split::SdkEvent::kSdkUpdate, [](split::SdkEvent, const split::EventMetadata* metadata) {
        std::string names;
        for (const auto& name : metadata->names) names += (names.empty() ? "" : ",") + name;
        Say(std::string("UPDATE ") +
            (metadata->type == split::EventMetadata::Type::kFlagUpdate ? "flags: " : "segments: ") + names);
    });
    Say("watching for " + std::to_string(duration) + " s; change something in the staging UI now");
    split::SyncMode last = factory.status().mode;
    std::map<std::string, std::string> treatments;
    Say(std::string("mode: ") + ModeName(last));
    for (const std::string& flag : flags) {
        treatments[flag] = factory.client().GetTreatment(flag);
        Say(flag + " = " + treatments[flag]);
    }
    for (int i = 0; i < duration * 5; ++i) {
        std::this_thread::sleep_for(milliseconds(200));
        const split::SyncMode mode = factory.status().mode;
        if (mode != last) Say(std::string("mode: ") + ModeName(mode));
        last = mode;
        for (const std::string& flag : flags) {
            const std::string now = factory.client().GetTreatment(flag);
            if (now != treatments[flag]) Say(flag + " changed: " + treatments[flag] + " -> " + now);
            treatments[flag] = now;
        }
    }
    return 0;
}

// Several keys on one factory: every key has its own memberships and readiness; the flags are shared.
int MultiKey(split::client_side::SplitFactory& factory) {
    int failures = 0;
    const auto expect = [&](const std::string& name, bool ok) {
        Say(std::string(ok ? "PASS " : "FAIL ") + name);
        failures += ok ? 0 : 1;
    };
    struct Case {
        std::string key;
        std::string segment, whitelist, config;
    };
    // rsdk_beta_users holds seg-1 and seg-2; "mayank" is whitelisted; cfg-on has the rsdk_config treatment.
    const std::vector<Case> cases = {{"seg-1", "on", "off", "off"},     {"seg-2", "on", "off", "off"},
                                     {"seg-9", "off", "off", "off"},    {"mayank", "off", "on", "off"},
                                     {"cfg-on", "off", "off", "on"}};
    std::vector<std::pair<std::string, split::client_side::SplitClient>> clients;
    for (const Case& c : cases) {
        const auto started = Clock::now();
        auto client = factory.client(c.key);
        const bool ready = Ready(client, seconds(10));
        const long ms = static_cast<long>(std::chrono::duration_cast<milliseconds>(Clock::now() - started).count());
        expect("key " + c.key + " ready (" + std::to_string(ms) + " ms)", ready);
        clients.emplace_back(c.key, std::move(client));
    }
    for (size_t i = 0; i < cases.size(); ++i) {
        const Case& c = cases[i];
        const auto& client = clients[i].second;
        expect("key " + c.key + " rsdk_segment=" + c.segment, client.GetTreatment("rsdk_segment") == c.segment);
        expect("key " + c.key + " rsdk_whitelist=" + c.whitelist, client.GetTreatment("rsdk_whitelist") == c.whitelist);
        const auto config = client.GetTreatmentWithConfig("rsdk_config");
        expect("key " + c.key + " rsdk_config=" + c.config, config.treatment == c.config);
        if (c.config == "on")
            expect("key cfg-on config string", config.config && *config.config == "{\"color\":\"blue\",\"size\":3}");
        else
            expect("key " + c.key + " has no config", !config.config);
    }
    // Same flags, same answer as a single-key factory would give for the shared rollout flag.
    expect("rsdk_rollout identical for one key through two clients",
           factory.client("seg-1").GetTreatment("rsdk_rollout") == clients[0].second.GetTreatment("rsdk_rollout"));
    // Destroying one client leaves the others working.
    clients[0].second.Destroy();
    expect("other keys keep evaluating after one client is destroyed", clients[1].second.GetTreatment("rsdk_segment") == "on");
    // A few more keys at once: each becomes ready on its own memberships.
    int ready_count = 0;
    std::vector<split::client_side::SplitClient> extra;
    const auto started = Clock::now();
    for (int i = 0; i < 20; ++i) extra.push_back(factory.client("mk-extra-" + std::to_string(i)));
    for (auto& client : extra) ready_count += Ready(client, seconds(20)) ? 1 : 0;
    Say("20 extra keys ready: " + std::to_string(ready_count) + " in " +
        std::to_string(static_cast<long>(std::chrono::duration_cast<milliseconds>(Clock::now() - started).count())) + " ms");
    expect("20 extra keys all ready", ready_count == 20);
    return failures == 0 ? 0 : 1;
}

int Track(split::client_side::SplitFactory& factory, const std::string& device) {
    const auto client = factory.client();
    const auto views = factory.manager().Splits();
    for (const auto& view : views) client.GetTreatment(view.name);
    const std::string traffic = views.empty() ? "user" : views.front().traffic_type;
    const bool queued = client.Track(traffic, "cpp_sdk_live_check", 1.0);
    Say(std::string("Track queued: ") + (queued ? "yes" : "no") + " (traffic type " + traffic + ")");
    const bool delivered = client.Flush(seconds(15));
    Say(std::string("Flush delivered everything: ") + (delivered ? "yes" : "no"));
    Say("check the staging UI for event cpp_sdk_live_check and impressions of key " + device);
    return queued && delivered ? 0 : 1;
}

size_t LogMark() {
    std::lock_guard<std::mutex> lock(g_seen);
    return g_logs.size();
}
// The listener runs on the SDK's events thread, so let it catch up before counting.
size_t ImpressionMark() {
    std::this_thread::sleep_for(milliseconds(300));
    std::lock_guard<std::mutex> lock(g_seen);
    return g_impressions.size();
}
// Whether a log line of at least `level` containing `text` was written since `from`.
bool Logged(size_t from, split::LogLevel level, const std::string& text) {
    std::lock_guard<std::mutex> lock(g_seen);
    for (size_t i = from; i < g_logs.size(); ++i)
        if (g_logs[i].first == level && g_logs[i].second.find(text) != std::string::npos) return true;
    return false;
}
size_t LoggedAtLeast(size_t from, split::LogLevel level) {
    std::lock_guard<std::mutex> lock(g_seen);
    size_t n = 0;
    for (size_t i = from; i < g_logs.size(); ++i) n += g_logs[i].first >= level ? 1 : 0;
    return n;
}
std::string LastLog(size_t from) {
    std::lock_guard<std::mutex> lock(g_seen);
    return g_logs.size() > from ? g_logs.back().second : "(nothing logged)";
}

// Rust plan V-1..V-19 and T-3..T-6 through the public API of a real factory: the return value, the log line
// and that an invalid call records no impression.
int Validate(split::client_side::SplitFactory& factory, const std::string& device) {
    using split::LogLevel;
    int failures = 0;
    const auto expect = [&](const std::string& name, bool ok, const std::string& detail = "") {
        Say(std::string(ok ? "PASS " : "FAIL ") + name + (ok || detail.empty() ? "" : "  <- " + detail));
        failures += ok ? 0 : 1;
    };
    const auto client = factory.client();
    const std::string flag = "rsdk_basic";
    const std::string baseline = client.GetTreatment(flag);
    expect("baseline treatment is a real one", baseline != "control", baseline);

    // Keys: factory.client(key) is the one place a key is passed. A bad key gives a client that does nothing.
    {
        size_t log = LogMark(), imp = ImpressionMark();
        const auto bad = factory.client("");
        expect("V-1 empty key: control", bad.GetTreatment(flag) == "control");
        expect("V-1 empty key: error logged", Logged(log, LogLevel::kError, "key"), LastLog(log));
        expect("V-1 empty key: no impression", ImpressionMark() == imp);
        expect("V-16 empty key: Track false", !bad.Track("user", "rsdk_validation"));
    }
    {
        size_t log = LogMark();
        const auto bad = factory.client(std::string(251, 'k'));
        expect("V-2 251-char key: control", bad.GetTreatment(flag) == "control");
        expect("V-2 251-char key: 'too long' logged", Logged(log, LogLevel::kError, "too long"), LastLog(log));
    }
    {
        size_t log = LogMark();
        const auto ok = factory.client(std::string(250, 'k'));
        expect("V-3 250-char key: ready", Ready(ok, seconds(15)));
        expect("V-3 250-char key: real treatment", ok.GetTreatment(flag) != "control");
        expect("V-3 250-char key: nothing at error level", LoggedAtLeast(log, LogLevel::kError) == 0, LastLog(log));
        ok.Destroy();
    }

    // Flag names.
    {
        size_t log = LogMark(), imp = ImpressionMark();
        expect("V-4 empty flag name: control", client.GetTreatment("") == "control");
        expect("V-4 empty flag name: error logged", Logged(log, LogLevel::kError, "feature_flag_name"), LastLog(log));
        expect("V-4 empty flag name: no impression", ImpressionMark() == imp);
    }
    {
        size_t log = LogMark();
        const size_t imp = ImpressionMark();
        const auto padded = client.GetTreatment(" " + flag + " ");
        std::this_thread::sleep_for(milliseconds(300));
        expect("V-5 padded flag name: treatment of the trimmed name", padded == baseline, padded);
        expect("V-5 padded flag name: warning logged", Logged(log, LogLevel::kWarning, "extra whitespace"), LastLog(log));
        std::lock_guard<std::mutex> lock(g_seen);
        expect("V-5 padded flag name: impression uses the trimmed name",
               g_impressions.size() == imp + 1 && g_impressions.back().impression.feature == flag);
    }
    {
        size_t log = LogMark(), imp = ImpressionMark();
        const auto out = client.GetTreatments({});
        expect("V-6 empty list: empty map", out.empty());
        expect("V-6 empty list: error logged", Logged(log, LogLevel::kError, "non-empty array"), LastLog(log));
        expect("V-6 empty list: no impression", ImpressionMark() == imp);
    }
    {
        size_t log = LogMark();
        const auto out = client.GetTreatments({flag, "", "rsdk_no_such_flag"});
        expect("V-7 mixed list: valid and unknown entries returned, empty one dropped",
               out.size() == 2 && out.count(flag) && out.at("rsdk_no_such_flag") == "control");
        expect("V-7 mixed list: one error for the empty entry", Logged(log, LogLevel::kError, "feature flag name"),
               LastLog(log));
    }

    // Track.
    struct TrackCase {
        std::string id, traffic, event;
        std::optional<double> value;
        bool expected;
        LogLevel level;
        std::string text;  // "" means no line at or above `level`
    };
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<TrackCase> cases = {
        {"V-8 empty event type", "user", "", std::nullopt, false, LogLevel::kError, "event_type"},
        {"V-9 event type 'bad name!'", "user", "bad name!", std::nullopt, false, LogLevel::kError,
         "must adhere to the regular expression"},
        {"V-10 80-char event type", "user", std::string(80, 'e'), std::nullopt, true, LogLevel::kError, ""},
        {"V-11 81-char event type", "user", std::string(81, 'e'), std::nullopt, false, LogLevel::kError,
         "must adhere to the regular expression"},
        {"V-12 event type with ':'", "user", "a:b", std::nullopt, true, LogLevel::kError, ""},
        {"V-13 empty traffic type", "", "rsdk_validation", std::nullopt, false, LogLevel::kError, "traffic_type"},
        {"V-14 upper-case traffic type", "USER", "rsdk_validation", std::nullopt, true, LogLevel::kWarning,
         "should be all lowercase"},
        {"V-15 NaN value", "user", "rsdk_validation", nan, false, LogLevel::kError, "value must be a number"},
        {"V-17 unknown traffic type", "rsdk_no_such_traffic", "rsdk_validation", std::nullopt, true, LogLevel::kError, ""},
        {"T-2 numeric value", "user", "rsdk_validation", 42.5, true, LogLevel::kError, ""},
    };
    for (const TrackCase& c : cases) {
        const size_t log = LogMark();
        const bool got = client.Track(c.traffic, c.event, c.value);
        expect(c.id + ": returns " + (c.expected ? "true" : "false"), got == c.expected);
        if (c.text.empty())
            expect(c.id + ": nothing at error level", LoggedAtLeast(log, LogLevel::kError) == 0, LastLog(log));
        else
            expect(c.id + ": '" + c.text + "' logged", Logged(log, c.level, c.text), LastLog(log));
    }
    {  // T-3 / T-4: property types
        const size_t log = LogMark();
        const split::Properties props = {{"sku", std::string("abc")}, {"vip", true}, {"qty", std::int64_t{3}},
                                         {"ratio", 0.5}, {"none", nullptr}};
        expect("T-3 string, bool, int, double and null properties: true",
               client.Track("user", "rsdk_validation", 10.0, props));
        expect("T-3 properties: nothing at warning level", LoggedAtLeast(log, LogLevel::kWarning) == 0, LastLog(log));
        const split::Properties list = {{"tags", std::vector<std::string>{"a", "b"}}};
        const size_t log2 = LogMark();
        const bool accepted = client.Track("user", "rsdk_validation", 10.0, list);
        Say(std::string("INFO T-4 list-valued property: Track=") + (accepted ? "true" : "false") + ", last log: " +
            LastLog(log2));
    }
    {  // T-5: more than 300 properties are trimmed with a warning, the event is still queued
        split::Properties many;
        for (int i = 0; i < 301; ++i) many["p" + std::to_string(i)] = std::int64_t{i};
        const size_t log = LogMark();
        expect("T-5 301 properties: true", client.Track("user", "rsdk_validation", 1.0, many));
        expect("T-5 301 properties: warning logged", Logged(log, LogLevel::kWarning, "300 properties"), LastLog(log));
    }
    {  // T-6: over 32768 bytes
        const split::Properties big = {{"blob", std::string(40000, 'x')}};
        const size_t log = LogMark();
        expect("T-6 properties over 32768 bytes: false", !client.Track("user", "rsdk_validation", 1.0, big));
        expect("T-6 properties over 32768 bytes: error logged", Logged(log, LogLevel::kError, "32768"), LastLog(log));
    }
    expect("events and impressions delivered", client.Flush(seconds(20)));

    // V-19: after Destroy every call answers with the safe value.
    {
        const auto doomed = factory.client(device + "-doomed");
        Ready(doomed, seconds(15));
        doomed.Destroy();
        const size_t log = LogMark();
        expect("V-19 destroyed client: GetTreatment control", doomed.GetTreatment(flag) == "control");
        expect("V-19 destroyed client: GetTreatments empty-valued control",
               doomed.GetTreatments({flag}).count(flag) == 0 || doomed.GetTreatments({flag}).at(flag) == "control");
        expect("V-19 destroyed client: Track false", !doomed.Track("user", "rsdk_validation"));
        Say("INFO V-19 destroyed client log: " + LastLog(log));
    }
    // V-18: the manager.
    {
        const size_t log = LogMark();
        const auto none = factory.manager().Split("");
        expect("V-18 manager Split(\"\"): nothing", !none.has_value());
        expect("V-18 manager Split(\"\"): error logged", Logged(log, LogLevel::kError, "feature_flag_name"), LastLog(log));
        expect("manager Split(flag): found", factory.manager().Split(flag).has_value());
        expect("manager Split(unknown): nothing", !factory.manager().Split("rsdk_no_such_flag").has_value());
    }
    // V-19 for the whole factory.
    {
        factory.Destroy();
        const size_t log = LogMark();
        expect("V-19 destroyed factory: GetTreatment control", client.GetTreatment(flag) == "control");
        expect("V-19 destroyed factory: documented message",
               Logged(log, split::LogLevel::kError, "Client has already been destroyed"), LastLog(log));
        expect("V-19 destroyed factory: Track false", !client.Track("user", "rsdk_validation"));
        expect("V-19 destroyed factory: GetTreatments is control-valued or empty",
               client.GetTreatments({flag}).empty() || client.GetTreatments({flag}).at(flag) == "control");
        expect("V-19 destroyed factory: Flush does not hang or throw", (client.Flush(seconds(2)), true));
        expect("V-19 destroyed factory: a second Destroy is harmless", (factory.Destroy(), true));
    }
    return failures == 0 ? 0 : 1;
}

// Impressions: what the listener hears under each setup. What reaches the service is read from
// events_tap.py (SPLIT_LIVE_EVENTS_URL), which prints every request it forwards.
int Impressions(const std::string& key, const std::string& device, const std::string& scenario) {
    using split::ImpressionsMode;
    int failures = 0;
    const auto expect = [&](const std::string& name, bool ok, const std::string& detail = "") {
        Say(std::string(ok ? "PASS " : "FAIL ") + name + (ok || detail.empty() ? "" : "  <- " + detail));
        failures += ok ? 0 : 1;
    };
    auto config = BaseConfig();
    config.set_streaming_enabled(false);
    config.set_impressions_mode(scenario == "optimized" || scenario == "count100" ? ImpressionsMode::kOptimized
                              : scenario == "none"                            ? ImpressionsMode::kNone
                                                                              : ImpressionsMode::kDebug);
    if (scenario == "nolabels") config.set_labels_enabled(false);
    if (scenario == "interval") config.set_impressions_refresh_rate(seconds(2));
    if (scenario == "bulk") {
        config.set_impressions_bulk_size(5000);
        config.set_impressions_queue_size(20000);
    }
    std::optional<split::client_side::SplitFactory> factory;
    if (!Open(key, device, config, &factory)) return 1;
    const auto client = factory->client();
    const std::string flag = "rsdk_basic";
    const auto wall = [] {
        return std::chrono::duration_cast<milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    };
    const auto heard = [&](size_t from) {
        std::this_thread::sleep_for(milliseconds(500));
        std::lock_guard<std::mutex> lock(g_seen);
        return std::vector<split::ImpressionData>(g_impressions.begin() + static_cast<long>(from), g_impressions.end());
    };

    if (scenario == "debug" || scenario == "optimized" || scenario == "none" || scenario == "nolabels") {
        const size_t from = ImpressionMark();
        for (int i = 0; i < 5; ++i) client.GetTreatment(flag);
        const auto got = heard(from);
        expect("I-5 listener hears all 5 calls in this mode", got.size() == 5, std::to_string(got.size()));
        if (got.size() == 5) {
            Say("INFO label=" + got[0].impression.label.value_or("(none)") + " instance=" + got[0].instance_id +
                " sdk=" + got[0].sdk_language_version);
            if (scenario == "nolabels")
                expect("I-7 labels off: label absent", !got[0].impression.label.has_value());
            else
                expect("I-6 label present", got[0].impression.label.has_value());
            if (scenario == "debug") {
                bool chain = !got[0].impression.previous_time.has_value();
                for (size_t i = 1; i < 5; ++i)
                    chain = chain && got[i].impression.previous_time == got[i - 1].impression.time;
                expect("I-11 each impression's previous time is the one before", chain);
            }
        }
        expect("flush accepted by the service", client.Flush(seconds(20)));
    } else if (scenario == "labels") {
        struct Case {
            std::string key, flag, label_part;
        };
        const std::vector<Case> cases = {{device, "rsdk_basic", ""},
                                         {"mayank", "rsdk_whitelist", "whitelisted"},
                                         {"seg-1", "rsdk_segment", "in segment rsdk_beta_users"},
                                         {"seg-9", "rsdk_segment", "default rule"},
                                         {device, "rsdk_no_such_flag", ""}};
        for (const Case& c : cases) {
            const auto bound = factory->client(c.key);
            Ready(bound, seconds(15));
            const size_t from = ImpressionMark();
            const auto details = split::detail::DetailsAccess::Get(bound, c.flag);
            const auto got = heard(from);
            const std::string label = got.empty() ? "(no impression)" : got[0].impression.label.value_or("(none)");
            Say("INFO I-6 " + c.key + " / " + c.flag + " -> " + details.treatment + ", impression label: " + label);
            if (!c.label_part.empty()) expect("I-6 " + c.flag + " label has '" + c.label_part + "'", label.find(c.label_part) != std::string::npos, label);
        }
        client.Flush(seconds(20));
    } else if (scenario == "props") {
        split::EvaluationOptions options;
        options.properties = split::Properties{{"userType", std::string("premium")}, {"loginCount", std::int64_t{42}}, {"isAdmin", true}};
        const size_t from = ImpressionMark();
        client.GetTreatment(flag, {}, options);
        const auto got = heard(from);
        expect("I-10 listener hears the call", got.size() == 1);
        if (!got.empty()) {
            Say("INFO properties=" + got[0].impression.properties.value_or("(none)"));
            expect("I-10 properties carried", got[0].impression.properties.has_value() &&
                                                  got[0].impression.properties->find("premium") != std::string::npos);
        }
        client.Flush(seconds(20));
    } else if (scenario == "interval") {
        const size_t from = ImpressionMark();
        Say("INFO call at wall-clock ms " + std::to_string(wall()) + " (refresh 2 s, no Flush)");
        client.GetTreatment(flag);
        std::this_thread::sleep_for(seconds(8));
        expect("I-12 listener heard it", heard(from).size() == 1);
        Say("INFO check the tap: the impressions POST must arrive within about 2-3 s of the call");
    } else if (scenario == "bulk") {
        for (int i = 0; i < 12000; ++i) client.GetTreatment(flag);
        expect("I-13 flush accepted", client.Flush(seconds(60)));
        Say("INFO check the tap: three POSTs of 5000, 5000 and 2000");
    } else if (scenario == "count100") {
        for (int i = 0; i < 100; ++i) client.GetTreatment(flag);
        expect("I-16 flush accepted", client.Flush(seconds(20)));
        Say("INFO check the tap: one impression and counts rc=100 for " + flag);
    } else if (scenario == "disabled") {
        std::string off;
        for (const auto& view : factory->manager().Splits())
            if (view.impressions_disabled) off += view.name + " ";
        Say("INFO flags with impressions disabled: " + (off.empty() ? "(none in this environment)" : off));
        const size_t from = ImpressionMark();
        for (int i = 0; i < 3; ++i) client.GetTreatment("rsdk_imp_off");
        client.GetTreatment(flag);
        const auto got = heard(from);
        size_t off_count = 0;
        for (const auto& d : got) off_count += d.impression.feature == "rsdk_imp_off" ? 1 : 0;
        Say("INFO listener heard " + std::to_string(got.size()) + " impressions, " + std::to_string(off_count) +
            " of them for rsdk_imp_off");
        expect("I-15 flag found", !off.empty());
        expect("I-15 flush accepted", client.Flush(seconds(20)));
        Say("INFO check the tap: no rsdk_imp_off impression in the bulk, but counts for it");
    } else {
        Say("unknown scenario " + scenario);
        return 2;
    }
    factory->Destroy();
    return failures == 0 ? 0 : 1;
}

// "plan=free;age=30" -> {plan: "free", age: 30}. A value is read as JSON when it parses (a whole number, a list of
// strings), otherwise it is a string: the same reading as the Dart and Python references.
split::Attributes ParseAttributes(const std::string& text) {
    split::Attributes out;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find(';', start);
        if (end == std::string::npos) end = text.size();
        const std::string pair = text.substr(start, end - start);
        start = end + 1;
        const size_t eq = pair.find('=');
        if (eq == std::string::npos) continue;
        const std::string name = pair.substr(0, eq), raw = pair.substr(eq + 1);
        const bool digits = !raw.empty() && raw.find_first_not_of("0123456789") == std::string::npos;
        if (digits) {
            out[name] = static_cast<std::int64_t>(std::stoll(raw));
        } else if (raw.size() >= 2 && raw.front() == '[' && raw.back() == ']') {
            std::vector<std::string> items;
            size_t at = 1;
            while (at < raw.size() - 1) {
                size_t comma = raw.find(',', at);
                if (comma == std::string::npos || comma > raw.size() - 1) comma = raw.size() - 1;
                std::string item = raw.substr(at, comma - at);
                item.erase(std::remove(item.begin(), item.end(), '"'), item.end());
                items.push_back(item);
                at = comma + 1;
            }
            out[name] = items;
        } else {
            out[name] = raw;
        }
    }
    return out;
}

int Parity(split::client_side::SplitFactory& factory, int argc, char** argv) {
    if (argc < 5) {
        Say("usage: parity OUTFILE [KEYS]");
        return 2;
    }
    const int keys = argc > 5 ? std::atoi(argv[5]) : 20;
    const std::vector<std::string> sets = {"", "plan=premium", "plan=free;age=30", "country=DE", "roles=[\"admin\"]",
                                           "app_version=2.1.0"};
    std::vector<std::string> flags;
    for (const auto& view : factory.manager().Splits()) flags.push_back(view.name);
    std::sort(flags.begin(), flags.end());
    std::ofstream out(argv[4]);
    size_t lines = 0;
    for (int n = 1; n <= keys; ++n) {
        const std::string key = "parity-key-" + std::to_string(n);
        const auto client = factory.client(key);
        if (!Ready(client, seconds(30))) {
            Say("key " + key + " not ready");
            return 1;
        }
        for (const std::string& set : sets) {
            const split::Attributes attributes = ParseAttributes(set);
            for (const std::string& flag : flags) {
                const auto d = split::detail::DetailsAccess::Get(client, flag, &attributes);
                out << key << '|' << set << '|' << flag << '|' << d.treatment << '|' << d.config.value_or("") << '|'
                    << d.label.value_or("") << '|' << (d.change_number ? std::to_string(*d.change_number) : "") << '\n';
                ++lines;
            }
        }
        client.Destroy();  // each served key costs a memberships fetch per poll
    }
    Say("wrote " + std::to_string(lines) + " lines for " + std::to_string(flags.size()) + " flags");
    return 0;
}

std::vector<std::string> SortedNames(const split::client_side::SplitFactory& factory) {
    std::vector<std::string> names;
    for (const auto& view : factory.manager().Splits()) names.push_back(view.name);
    std::sort(names.begin(), names.end());
    return names;
}

std::vector<std::string> Keys(const split::Treatments& treatments) {
    std::vector<std::string> keys;
    for (const auto& [name, treatment] : treatments) keys.push_back(name);
    return keys;  // a std::map: already sorted
}

// Flag sets against staging: rsdk_set_be1 and rsdk_set_be2 are in "backend", rsdk_set_fe1 in "frontend".
int FlagSets(const std::string& key, const std::string& device) {
    using split::LogLevel;
    int failures = 0;
    const auto expect = [&](const std::string& name, bool ok, const std::string& detail = "") {
        Say(std::string(ok ? "PASS " : "FAIL ") + name + (ok || detail.empty() ? "" : "  <- " + detail));
        failures += ok ? 0 : 1;
    };
    const std::vector<std::string> backend = {"rsdk_set_be1", "rsdk_set_be2"};
    const std::vector<std::string> both = {"rsdk_set_be1", "rsdk_set_be2", "rsdk_set_fe1"};
    {  // no filter: everything is synchronized and every set can be asked for
        std::optional<split::client_side::SplitFactory> factory;
        if (!Open(key, device, BaseConfig(), &factory)) return 1;
        const auto client = factory->client();
        expect("unfiltered: all 19 flags synchronized", SortedNames(*factory).size() == 19);
        expect("set backend -> be1, be2", Keys(client.GetTreatmentsByFlagSet("backend")) == backend);
        expect("set frontend -> fe1", Keys(client.GetTreatmentsByFlagSet("frontend")) ==
                                          std::vector<std::string>{"rsdk_set_fe1"});
        expect("sets backend+frontend -> all three", Keys(client.GetTreatmentsByFlagSets({"backend", "frontend"})) == both);
        expect("treatments are 'on'", client.GetTreatmentsByFlagSet("backend").at("rsdk_set_be1") == "on");
        expect("padded and upper-case set name is normalized", Keys(client.GetTreatmentsByFlagSet(" BackEnd ")) == backend);
        expect("with-config variants agree",
               client.GetTreatmentsWithConfigByFlagSets({"backend", "frontend"}).size() == 3 &&
                   client.GetTreatmentsWithConfigByFlagSet("backend").size() == 2);
        {
            const size_t log = LogMark();
            expect("unknown set -> empty", client.GetTreatmentsByFlagSet("nope").empty());
            expect("unknown set: warning logged", LoggedAtLeast(log, LogLevel::kWarning) >= 1, LastLog(log));
        }
        {
            const size_t log = LogMark();
            expect("invalid set name -> empty", client.GetTreatmentsByFlagSet("bad name!").empty());
            expect("invalid set name: error logged", Logged(log, LogLevel::kError, "flag set"), LastLog(log));
        }
        {
            const size_t log = LogMark();
            expect("empty set name -> empty", client.GetTreatmentsByFlagSet("").empty());
            expect("empty set name: error logged", LoggedAtLeast(log, LogLevel::kError) >= 1, LastLog(log));
        }
        expect("no sets -> empty", client.GetTreatmentsByFlagSets({}).empty());
        {
            const size_t log = LogMark(), imp = ImpressionMark();
            client.GetTreatmentsByFlagSet("backend");
            std::this_thread::sleep_for(milliseconds(300));
            Say("INFO impressions recorded by a set call: " + std::to_string(ImpressionMark() - imp) + " (2 expected)");
            (void)log;
        }
        factory->Destroy();
    }
    const auto filtered = [&](const std::vector<std::string>& sets, const std::string& name,
                              const std::vector<std::string>& expected_names) {
        auto config = BaseConfig();
        config.set_flag_filter(split::FlagFilter::BySets(sets));
        std::optional<split::client_side::SplitFactory> factory;
        if (!Open(key, device, config, &factory)) {
            expect(name + ": ready", false);
            return;
        }
        const auto client = factory->client();
        expect(name + ": synchronized exactly " + Join(expected_names), SortedNames(*factory) == expected_names,
               Join(SortedNames(*factory)));
        expect(name + ": a flag outside the filter is control", client.GetTreatment("rsdk_basic") == "control");
        expect(name + ": a flag inside the filter evaluates", client.GetTreatment("rsdk_set_be1") == "on");
        const size_t log = LogMark();
        const auto other = client.GetTreatmentsByFlagSet("frontend");
        Say("INFO " + name + ": set frontend -> " + Join(Keys(other)) + " | last log: " + LastLog(log));
        if (sets == std::vector<std::string>{"backend"})
            expect(name + ": a set outside the filter is empty and warned about",
                   other.empty() && LoggedAtLeast(log, LogLevel::kWarning) >= 1);
        factory->Destroy();
    };
    filtered({"backend"}, "filter backend", backend);
    filtered({"backend", "frontend"}, "filter backend+frontend", both);
    filtered({" Backend ", "bad name!", "backend"}, "filter with a padded, an invalid and a duplicate name", backend);
    return failures == 0 ? 0 : 1;
}

int Events(const std::string& key, const std::string& device, const std::string& scenario) {
    int failures = 0;
    const auto expect = [&](const std::string& name, bool ok, const std::string& detail = "") {
        Say(std::string(ok ? "PASS " : "FAIL ") + name + (ok || detail.empty() ? "" : "  <- " + detail));
        failures += ok ? 0 : 1;
    };
    auto config = BaseConfig();
    config.set_streaming_enabled(false);
    if (scenario == "interval") config.set_events_push_rate(seconds(5));
    if (scenario == "queue") config.set_events_queue_size(100);
    if (scenario == "impqueue") {
        config.set_impressions_mode(split::ImpressionsMode::kDebug);
        config.set_impressions_queue_size(1000);
    }
    std::optional<split::client_side::SplitFactory> factory;
    if (!Open(key, device, config, &factory)) return 1;
    const auto client = factory->client();
    const auto wall = [] {
        return std::chrono::duration_cast<milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    };
    if (scenario == "interval") {
        const split::Properties props = {{"sku", std::string("abc")}, {"vip", true}, {"qty", std::int64_t{3}}};
        expect("Track queued", client.Track("user", "rsdk_purchase", 42.5, props));
        Say("INFO tracked at wall-clock ms " + std::to_string(wall()) + " (push rate 5 s, no Flush)");
        std::this_thread::sleep_for(seconds(9));
        Say("INFO the tap must show the event within about 5 s of the call");
    } else if (scenario == "destroy") {
        expect("Track queued", client.Track("user", "rsdk_purchase", 1.0));
        client.GetTreatment("rsdk_basic");
        Say("INFO destroying at wall-clock ms " + std::to_string(wall()) + " (push rate is the default 10 s)");
    } else if (scenario == "queue") {
        int accepted = 0, refused = 0;
        for (int i = 0; i < 150; ++i) (client.Track("user", "rsdk_purchase", static_cast<double>(i)) ? accepted : refused)++;
        Say("INFO accepted " + std::to_string(accepted) + ", refused " + std::to_string(refused));
        expect("T-8 the queue takes 100 and refuses the rest", accepted == 100 && refused == 50);
        expect("flush accepted", client.Flush(seconds(20)));
        expect("T-8 after the flush the queue takes events again", client.Track("user", "rsdk_purchase", 1.0));
    } else if (scenario == "impqueue") {
        const size_t from = ImpressionMark();
        for (int i = 0; i < 5000; ++i) client.GetTreatment("rsdk_basic");
        std::this_thread::sleep_for(seconds(1));
        Say("INFO listener heard " + std::to_string(ImpressionMark() - from) + " of 5000 calls");
        expect("I-14 flush accepted", client.Flush(seconds(30)));
        Say("INFO the tap must show 1000 impressions; the usage metrics at Destroy count the rest as dropped");
    } else {
        Say("unknown scenario " + scenario);
        return 2;
    }
    factory->Destroy();
    return failures == 0 ? 0 : 1;
}

int Network(const std::string& key, const std::string& device, int argc, char** argv) {
    int failures = 0;
    const auto expect = [&](const std::string& name, bool ok, const std::string& detail = "") {
        Say(std::string(ok ? "PASS " : "FAIL ") + name + (ok || detail.empty() ? "" : "  <- " + detail));
        failures += ok ? 0 : 1;
    };
    if (argc < 6) {
        Say("usage: network KIND ARGS... ready|notready");
        return 2;
    }
    const std::string kind = argv[4], want = argv[argc - 1];
    auto config = BaseConfig();
    config.set_streaming_enabled(false);
    config.set_connection_timeout(std::chrono::milliseconds(3000));
    if (kind == "proxy") {
        const std::string url = std::string("http://127.0.0.1:") + argv[5];
        const std::string how = argc > 6 ? argv[6] : "none";
        config.set_proxy(url);
        if (how == "basic" && argc > 8) config.set_proxy_basic_auth(argv[7], argv[8]);
        if (how == "bearer" && argc > 7) {
            const std::string token = argv[7];
            config.set_proxy_bearer_token([token] { return token; });
        }
    } else if (kind == "pin") {
        config.set_tls_pinned_public_keys("sdk.split-stage.io", {argv[5]});
    } else if (kind == "ca") {
        std::ifstream pem(argv[5]);
        std::string text((std::istreambuf_iterator<char>(pem)), std::istreambuf_iterator<char>());
        config.set_tls_ca_pem(text);
    }
    auto created = split::client_side::SplitFactory::TryCreate(key, device, config);
    if (!created.ok()) {
        Say(std::string("create failed: ") + Redact(created.error->what()));
        expect("factory creation returns an error value only for 'notready' setups", want == "notready");
        return failures == 0 ? 0 : 1;
    }
    auto factory = *created.value;
    const auto started = Clock::now();
    bool ready = true;
    try {
        ready = Ready(factory, seconds(want == "ready" ? 30 : 12));
    } catch (const split::SdkError& error) {
        ready = false;
        Say(std::string("not ready: ") + Redact(error.what()));
    }
    const long ms = static_cast<long>(std::chrono::duration_cast<milliseconds>(Clock::now() - started).count());
    Say(std::string("ready=") + (ready ? "yes" : "no") + " after " + std::to_string(ms) + " ms");
    expect("readiness is " + want, ready == (want == "ready"));
    const auto client = factory.client();
    const auto begun = Clock::now();
    const std::string t = client.GetTreatment("rsdk_basic");
    const long eval_us = static_cast<long>(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - begun).count());
    expect("evaluation never blocks (" + std::to_string(eval_us) + " us)", eval_us < 50000);
    expect(ready ? "a ready SDK gives a real treatment" : "an unready SDK gives control", ready ? t != "control" : t == "control", t);
    if (kind == "sinks") {
        expect("Track is queued", client.Track("user", "rsdk_purchase", 1.0));
        const auto f0 = Clock::now();
        const bool delivered = client.Flush(seconds(3));
        const long flush_ms = static_cast<long>(std::chrono::duration_cast<milliseconds>(Clock::now() - f0).count());
        Say("INFO Flush(3 s) delivered=" + std::string(delivered ? "yes" : "no") + " in " + std::to_string(flush_ms) + " ms");
        expect("Flush returns within about its timeout", flush_ms < 4500);
    }
    const auto d0 = Clock::now();
    factory.Destroy();
    const long destroy_ms = static_cast<long>(std::chrono::duration_cast<milliseconds>(Clock::now() - d0).count());
    Say("INFO Destroy took " + std::to_string(destroy_ms) + " ms");
    expect("Destroy returns within the flush timeout plus a margin", destroy_ms < 9000);
    return failures == 0 ? 0 : 1;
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
        config.set_retry_enabled(false);
        auto result = split::client_side::SplitFactory::TryCreate("0000000000000000000000000000000000bad", device, config);
        bool threw = false, ready = true;
        const auto begin = Clock::now();
        if (result.ok()) {
            try {
                ready = Ready(*result.value, seconds(8));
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
        config.set_split_proxy("http://127.0.0.1:1");
        auto result = split::client_side::SplitFactory::TryCreate(key, device, config);
        bool timed_out = false;
        if (result.ok()) {
            try {
                timed_out = !Ready(*result.value, seconds(3));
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
    const auto views = factory.manager().Splits();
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

// Many keys for a long time: 50 live keys evaluated by four threads, one Track per key every 10 s, and every 20 s
// the oldest key's client is destroyed and a new key added (a new key renews the streaming token). Anything that
// returns control for a ready key, a key that never becomes ready, or growth in memory or threads shows up here.
int SoakKeys(split::client_side::SplitFactory& factory, int argc, char** argv) {
    const int duration = argc > 4 ? std::atoi(argv[4]) : 3600;
    const int live = argc > 5 ? std::atoi(argv[5]) : 50;
    const bool churn = !(argc > 6 && std::string(argv[6]) == "nochurn");
    std::vector<std::string> flags;
    for (const auto& view : factory.manager().Splits()) flags.push_back(view.name);
    std::mutex mutex;
    std::deque<std::pair<std::string, split::client_side::SplitClient>> clients;
    int next_key = 0;
    std::atomic<long> evaluations{0}, controls{0}, churns{0}, slow{0}, not_ready{0};
    const auto add_key = [&] {
        const std::string key = "soak-key-" + std::to_string(next_key++);
        auto client = factory.client(key);
        if (!Ready(client, seconds(30))) ++not_ready;
        std::lock_guard<std::mutex> lock(mutex);
        clients.emplace_back(key, std::move(client));
    };
    for (int i = 0; i < live; ++i) add_key();
    Say("opened " + std::to_string(live) + " keys, " + std::to_string(flags.size()) + " flags");
    std::atomic<bool> stop{false};
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t) {
        workers.emplace_back([&, t] {
            size_t turn = static_cast<size_t>(t);
            while (!stop) {
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    if (!clients.empty()) {
                        const auto& client = clients[turn++ % clients.size()].second;
                        for (const std::string& flag : flags) {
                            const auto started = Clock::now();
                            const auto treatment = client.GetTreatment(flag);
                            if (Clock::now() - started > milliseconds(50)) ++slow;
                            if (treatment == "control") ++controls;
                            ++evaluations;
                        }
                    }
                }
                std::this_thread::sleep_for(milliseconds(250));
            }
        });
    }
    int tracked = 0;
    for (int elapsed = 0; elapsed < duration; elapsed += 10) {
        std::this_thread::sleep_for(seconds(10));
        {
            std::lock_guard<std::mutex> lock(mutex);
            for (auto& entry : clients) entry.second.Track("user", "soak_event", 1.0);
            tracked += static_cast<int>(clients.size());
        }
        if (churn && (elapsed / 10) % 2 == 1) {
            std::optional<std::pair<std::string, split::client_side::SplitClient>> oldest;
            {
                std::lock_guard<std::mutex> lock(mutex);
                oldest.emplace(std::move(clients.front()));
                clients.pop_front();
            }
            oldest->second.Destroy();
            add_key();
            ++churns;
        }
        if ((elapsed / 10) % 6 == 5) {
            Say("t=" + std::to_string(elapsed + 10) + "s evaluations=" + std::to_string(evaluations.load()) +
                " controls=" + std::to_string(controls.load()) + " slow=" + std::to_string(slow.load()) +
                " churns=" + std::to_string(churns.load()) + " not_ready=" + std::to_string(not_ready.load()) +
                " tracked=" + std::to_string(tracked) + " " + Rss() + " mode=" + ModeName(factory.status().mode));
        }
    }
    stop = true;
    for (auto& worker : workers) worker.join();
    const bool ok = controls == 0 && slow == 0 && not_ready == 0;
    Say(std::string(ok ? "PASS" : "FAIL") + " soakkeys: " + std::to_string(evaluations.load()) + " evaluations, " +
        std::to_string(controls.load()) + " control, " + std::to_string(slow.load()) + " slow, " +
        std::to_string(not_ready.load()) + " keys not ready");
    return ok ? 0 : 1;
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
                for (const auto& view : factory->manager().Splits())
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
    g_capture_impressions = mode == "validate" || mode == "impressions" || mode == "flagsets" || mode == "events";
    g_capture_logs = mode == "validate" || mode == "flagsets";
    try {
        const char* env = std::getenv("SPLIT_LIVE_ENV");
        const char* streaming = std::getenv("SPLIT_LIVE_STREAMING");
        Say("environment: " + std::string(env && std::string(env) == "prod" ? "prod" : "staging") + ", streaming " +
            (streaming && std::string(streaming) == "0" ? "off" : "on"));
        if (mode == "negative") return Negative(g_secret, device);
        if (mode == "outage") return Outage(g_secret, device, argc, argv);
        if (mode == "network") return Network(g_secret, device, argc, argv);
        if (mode == "events") return Events(g_secret, device, argc > 4 ? argv[4] : "interval");
        if (mode == "flagsets") return FlagSets(g_secret, device);
        if (mode == "impressions") return Impressions(g_secret, device, argc > 4 ? argv[4] : "debug");
        std::optional<split::client_side::SplitFactory> factory;
        if (!Open(g_secret, device, BaseConfig(), &factory)) return 1;
        int code = 2;
        if (mode == "discover") code = Discover(*factory, device);
        if (mode == "evaluate") code = Evaluate(*factory, device, argc, argv);
        if (mode == "rules") code = Rules(*factory, device);
        if (mode == "watch") code = Watch(*factory, device, argc, argv);
        if (mode == "track") code = Track(*factory, device);
        if (mode == "multikey") code = MultiKey(*factory);
        if (mode == "validate") code = Validate(*factory, device);
        if (mode == "parity") code = Parity(*factory, argc, argv);
        if (mode == "soak") code = Soak(*factory, device, argc, argv);
        if (mode == "soakkeys") code = SoakKeys(*factory, argc, argv);
        factory->Destroy();
        return code;
    } catch (const std::exception& error) {
        Say(std::string("unexpected exception: ") + Redact(error.what()));
        return 1;
    }
}
