// The SDK's logging front end (sdk/logging.hpp): the level threshold and SPLIT_LOG_LEVEL, the stderr line format, and
// how lines reach set_logger and set_log_handler.

#include <chrono>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "check.hpp"
#include "client_side/settings.hpp"
#include "runtime/api.hpp"
#include "runtime/environment.hpp"
#include "runtime/fork.hpp"
#include "runtime/log_throttle.hpp"
#include "runtime/logger.hpp"
#include "sdk/inner.hpp"
#include "sdk/logging.hpp"
#include "server_config.hpp"
#include "split/client_side.hpp"
#include "split/client_side/config.hpp"

using namespace std::chrono_literals;

namespace {

// Sets SPLIT_LOG_LEVEL for one scope and restores what was there.
class ScopedLogLevelEnv {
public:
    explicit ScopedLogLevelEnv(const char* value) {
        if (const char* old = split::runtime::GetEnv("SPLIT_LOG_LEVEL")) old_ = old;
        Set(value);
    }
    ~ScopedLogLevelEnv() { Set(old_ ? old_->c_str() : nullptr); }
    ScopedLogLevelEnv(const ScopedLogLevelEnv&) = delete;
    ScopedLogLevelEnv& operator=(const ScopedLogLevelEnv&) = delete;

private:
    static void Set(const char* value) {
#if defined(_WIN32)
        _putenv_s("SPLIT_LOG_LEVEL", value ? value : "");
#else
        if (value) {
            setenv("SPLIT_LOG_LEVEL", value, 1);
        } else {
            unsetenv("SPLIT_LOG_LEVEL");
        }
#endif
    }
    std::optional<std::string> old_;
};

struct Captured {
    std::vector<split::LogRecord> records;
};

split::client_side::Config CapturingConfig(Captured& captured) {
    split::client_side::Config config;
    config.set_log_handler([&captured](const split::LogRecord& r) { captured.records.push_back(r); });
    return config;
}

void WriteOneOfEach(const split::runtime::Logger& logger) {
    logger.Debug("d");
    logger.Info("i");
    logger.Warning("w");
    logger.Error("e");
}

std::vector<split::LogLevel> Levels(const Captured& captured) {
    std::vector<split::LogLevel> out;
    for (const auto& r : captured.records) out.push_back(r.level);
    return out;
}

}  // namespace

SPLIT_TEST(logging_parse_log_level_accepts_the_documented_names) {
    using split::LogLevel;
    using split::detail::ParseLogLevel;
    CHECK(ParseLogLevel("debug") == LogLevel::kDebug);
    CHECK(ParseLogLevel("INFO") == LogLevel::kInfo);
    CHECK(ParseLogLevel(" Warn ") == LogLevel::kWarning);
    CHECK(ParseLogLevel("warning") == LogLevel::kWarning);
    CHECK(ParseLogLevel("error") == LogLevel::kError);
    CHECK(ParseLogLevel("none") == LogLevel::kNone);
    CHECK(ParseLogLevel("off") == LogLevel::kNone);
    CHECK(!ParseLogLevel(""));
    CHECK(!ParseLogLevel("verbose"));
    CHECK(!ParseLogLevel("3"));
}

SPLIT_TEST(environment_getenv_preserves_values_and_reports_missing_variables) {
    constexpr const char* kName = "SPLIT_TEST_GETENV";
    constexpr const char* kOtherName = "SPLIT_TEST_GETENV_OTHER";
    const auto set = [](const char* name, const char* value) {
#if defined(_WIN32)
        CHECK_EQ(_putenv_s(name, value ? value : ""), 0);
#else
        if (value) {
            CHECK_EQ(setenv(name, value, 1), 0);
        } else {
            CHECK_EQ(unsetenv(name), 0);
        }
#endif
    };
    set(kName, nullptr);
    set(kOtherName, nullptr);
    CHECK(split::runtime::GetEnv(kName) == nullptr);
    set(kName, "value");
    set(kOtherName, "other");
    const char* value = split::runtime::GetEnv(kName);
    const char* other = split::runtime::GetEnv(kOtherName);
    CHECK(value != nullptr);
    CHECK(other != nullptr);
    CHECK_EQ(std::string(value), "value");
    CHECK_EQ(std::string(other), "other");
    set(kName, nullptr);
    set(kOtherName, nullptr);
    CHECK(split::runtime::GetEnv(kName) == nullptr);
}

SPLIT_TEST(logging_stderr_line_has_timestamp_level_factory_thread_and_component) {
    split::LogRecord record;
    record.level = split::LogLevel::kWarning;
    // 2026-12-19T10:15:02.123Z
    record.time = std::chrono::system_clock::time_point(std::chrono::milliseconds(1797675302123LL));
    record.component = "sync:streaming";
    record.message = "Falling back to polling.";
    record.factory_id = 3;
    record.thread_id = 4242;
    CHECK_EQ(split::detail::FormatLogLine(record),
             std::string("2026-12-19T10:15:02.123Z WARN  [split#3] [tid 4242] sync:streaming: Falling back to "
                         "polling.\n"));

    record.level = split::LogLevel::kError;
    record.component.clear();
    record.message = "first\nsecond\r";
    CHECK_EQ(split::detail::FormatLogLine(record),
             std::string("2026-12-19T10:15:02.123Z ERROR [split#3] [tid 4242] first\\nsecond\\r\n"));
}

SPLIT_TEST(logging_default_level_is_warning) {
    ScopedLogLevelEnv env(nullptr);
    Captured captured;
    const auto config = CapturingConfig(captured);
    const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(config));
    CHECK(!logger.Enabled(split::runtime::LogLevel::kDebug));
    CHECK(!logger.Enabled(split::runtime::LogLevel::kInfo));
    CHECK(logger.Enabled(split::runtime::LogLevel::kWarning));
    WriteOneOfEach(logger);
    CHECK((Levels(captured) == std::vector<split::LogLevel>{split::LogLevel::kWarning, split::LogLevel::kError}));
}

SPLIT_TEST(logging_set_log_level_sets_the_threshold) {
    ScopedLogLevelEnv env(nullptr);
    {
        Captured captured;
        auto config = CapturingConfig(captured);
        config.set_log_level(split::LogLevel::kDebug);
        WriteOneOfEach(split::detail::MakeLogger(split::client_side::SettingsOf(config)));
        CHECK_EQ(captured.records.size(), 4u);
    }
    {
        Captured captured;
        auto config = CapturingConfig(captured);
        config.set_log_level(split::LogLevel::kError);
        WriteOneOfEach(split::detail::MakeLogger(split::client_side::SettingsOf(config)));
        CHECK((Levels(captured) == std::vector<split::LogLevel>{split::LogLevel::kError}));
    }
    {
        Captured captured;
        auto config = CapturingConfig(captured);
        config.set_log_level(split::LogLevel::kNone);
        const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(config));
        CHECK(!logger.Enabled(split::runtime::LogLevel::kError));
        WriteOneOfEach(logger);
        CHECK(captured.records.empty());
    }
}

SPLIT_TEST(logging_environment_variable_overrides_the_configured_level) {
    Captured captured;
    auto config = CapturingConfig(captured);
    config.set_log_level(split::LogLevel::kError);
    {
        ScopedLogLevelEnv env("debug");
        WriteOneOfEach(split::detail::MakeLogger(split::client_side::SettingsOf(config)));
        CHECK_EQ(captured.records.size(), 4u);
    }
    captured.records.clear();
    {
        ScopedLogLevelEnv env("none");
        WriteOneOfEach(split::detail::MakeLogger(split::client_side::SettingsOf(config)));
        CHECK(captured.records.empty());
    }
}

SPLIT_TEST(logging_invalid_environment_variable_is_reported_and_ignored) {
    ScopedLogLevelEnv env("loud");
    Captured captured;
    auto config = CapturingConfig(captured);
    config.set_log_level(split::LogLevel::kWarning);
    const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(config));
    CHECK_EQ(captured.records.size(), 1u);
    if (!captured.records.empty()) {
        const auto& r = captured.records.front();
        CHECK(r.level == split::LogLevel::kWarning);
        CHECK_EQ(r.component, std::string("config"));
        CHECK(r.message.find("SPLIT_LOG_LEVEL") != std::string::npos);
        CHECK(r.message.find("\"loud\"") != std::string::npos);
        CHECK(r.message.find("WARN") != std::string::npos);
    }
    CHECK(!logger.Enabled(split::runtime::LogLevel::kInfo));
}

SPLIT_TEST(logging_handler_receives_the_record_metadata) {
    ScopedLogLevelEnv env(nullptr);
    Captured captured;
    auto config = CapturingConfig(captured);
    config.set_log_level(split::LogLevel::kDebug);
    const auto before = std::chrono::system_clock::now();
    const auto first = split::detail::MakeLogger(split::client_side::SettingsOf(config));
    const auto second = split::detail::MakeLogger(split::client_side::SettingsOf(config));
    first.Log(split::runtime::LogLevel::kInfo, "sync:streaming", 105, "connected");
    second.Warning("w");
    std::uint64_t worker_thread = 0;
    std::thread([&] {
        first.Error("factory", "from another thread");
        worker_thread = split::detail::CurrentThreadId();
    }).join();
    const auto after = std::chrono::system_clock::now();

    CHECK_EQ(captured.records.size(), 3u);
    if (captured.records.size() != 3u) return;
    const auto& a = captured.records[0];
    CHECK(a.level == split::LogLevel::kInfo);
    CHECK_EQ(a.component, std::string("sync:streaming"));
    CHECK_EQ(a.code, 105);
    CHECK_EQ(a.message, std::string("connected"));
    CHECK(a.time >= before && a.time <= after);
    CHECK(a.thread_id == split::detail::CurrentThreadId());
    CHECK(a.thread_id != 0);

    const auto& b = captured.records[1];
    CHECK(b.component.empty() && b.code == 0);
    // Each logger is one factory's: the second one has the next id.
    CHECK_EQ(b.factory_id, a.factory_id + 1);

    const auto& c = captured.records[2];
    CHECK_EQ(c.factory_id, a.factory_id);
    CHECK_EQ(c.thread_id, worker_thread);
    CHECK(c.thread_id != a.thread_id);
}

SPLIT_TEST(logging_text_logger_gets_component_prefixed_text_below_the_handler) {
    ScopedLogLevelEnv env(nullptr);
    std::vector<std::string> text;
    std::vector<split::LogRecord> records;
    split::client_side::Config config;
    config.set_log_level(split::LogLevel::kInfo).set_logger([&](split::LogLevel, const std::string& m) {
        text.push_back(m);
    });
    const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(config));
    logger.Info("sync", "polling every 60s");
    logger.Info("no component");
    logger.Debug("dropped");
    CHECK((text == std::vector<std::string>{"sync: polling every 60s", "no component"}));

    // With both, the handler wins.
    config.set_log_handler([&](const split::LogRecord& r) { records.push_back(r); });
    split::detail::MakeLogger(split::client_side::SettingsOf(config)).Info("x");
    CHECK_EQ(text.size(), 2u);
    CHECK_EQ(records.size(), 1u);
}

SPLIT_TEST(logging_exceptions_from_the_application_sink_are_dropped) {
    ScopedLogLevelEnv env(nullptr);
    split::client_side::Config config;
    config.set_log_handler([](const split::LogRecord&) { throw std::runtime_error("sink failed"); });
    const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(config));
    logger.Error("must not throw");  // noexcept: a throw would terminate the test run
    CHECK(true);
}

SPLIT_TEST(logging_runtime_logger_text_sink_sees_every_level_and_the_component) {
    std::vector<std::string> seen;
    const split::runtime::Logger logger([&](split::runtime::LogLevel, const std::string& m) { seen.push_back(m); });
    CHECK(logger.Enabled(split::runtime::LogLevel::kDebug));
    logger.Debug("sync", "a");
    logger.Debug("b");
    CHECK((seen == std::vector<std::string>{"sync: a", "b"}));
    CHECK(!split::runtime::Logger().Enabled(split::runtime::LogLevel::kError));
}

SPLIT_TEST(logging_with_component_tags_lines_that_name_none) {
    std::vector<std::string> seen;
    const split::runtime::Logger base([&](split::runtime::LogLevel, const std::string& m) { seen.push_back(m); });
    const auto http = base.WithComponent("http");
    http.Debug("GET /x");
    http.Warning("sync", "explicit component wins");
    base.Info("untagged");
    CHECK(std::string(http.component()) == "http");
    CHECK(std::string(base.component()).empty());
    CHECK((seen == std::vector<std::string>{"http: GET /x", "sync: explicit component wins", "untagged"}));
}

SPLIT_TEST(logging_with_component_reaches_the_handler_as_the_record_component) {
    Captured captured;
    auto config = CapturingConfig(captured);
    config.set_log_level(split::LogLevel::kDebug);
    const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(config)).WithComponent("cache");
    logger.Info("loaded");
    CHECK(captured.records.size() == 1);
    CHECK(captured.records[0].component == "cache");
    CHECK(captured.records[0].message == "loaded");
}

SPLIT_TEST(logging_mask_sdk_key_keeps_only_the_last_four_characters) {
    CHECK(split::runtime::MaskSdkKey("abcdefghijklmnop1234") == "...1234");
    CHECK(split::runtime::MaskSdkKey("short") == "...");
    CHECK(split::runtime::MaskSdkKey("") == "...");
}

SPLIT_TEST(logging_redact_url_credentials_drops_user_and_password) {
    CHECK(split::runtime::RedactUrlCredentials("http://user:secret@proxy:3128") == "http://***@proxy:3128");
    CHECK(split::runtime::RedactUrlCredentials("https://proxy.example:8443/x") == "https://proxy.example:8443/x");
}

SPLIT_TEST(logging_describe_config_carries_no_secret) {
    auto config = ServerRuntimeConfig("secret-sdk-key-value-WXYZ");
    config.proxy = split::runtime::ProxyConfig{"http://puser:ppass@proxy.internal:3128", {{"buser", "bpass"}}, {}};
    config.tls.ca_pem = std::string("-----BEGIN CERTIFICATE-----PEMBODY");
    config.tls.client_identity_pem = std::string("-----BEGIN PRIVATE KEY-----KEYBODY");
    config.header_hook = [] { return std::map<std::string, std::string>{{"X-Hdr", "hdr-secret"}}; };
    config.urls.sdk = "https://guser:gpass@gateway.internal/api?token=qsecret";
    config.urls.events = "https://events.internal/api#fsecret";
    config.urls.auth = "https://auth.internal:8443/t/psecret/api";
    const std::string line = split::runtime::DescribeConfig(config);
    for (const char* secret : {"secret-sdk-key-value", "puser", "ppass", "buser", "bpass", "PEMBODY", "KEYBODY",
                               "hdr-secret", "guser", "gpass", "qsecret", "fsecret", "psecret"}) {
        CHECK(line.find(secret) == std::string::npos);
    }
    CHECK(line.find("...WXYZ") != std::string::npos);
    CHECK(line.find("proxy.internal:3128") != std::string::npos);
    CHECK(line.find("sdk_url=https://***@gateway.internal/...") != std::string::npos);
    CHECK(line.find("events_url=https://events.internal/...") != std::string::npos);
    CHECK(line.find("auth_url=https://auth.internal:8443/...") != std::string::npos);
    CHECK(line.find("tls_ca=custom") != std::string::npos);
}

SPLIT_TEST(logging_describe_environment_names_the_platform_and_libraries) {
    const std::string line = split::runtime::DescribeEnvironment();
    for (const char* key : {"os=", "arch=", "cpus=", "pid=", "compiler=", "curl=", "tls=", "zlib="}) {
        CHECK(line.find(key) != std::string::npos);
    }
    CHECK(line.find('\n') == std::string::npos);
}

SPLIT_TEST(logging_throttle_writes_the_first_line_and_counts_the_rest) {
    split::runtime::LogThrottle throttle(std::chrono::milliseconds(50));
    const auto first = throttle.Next();
    CHECK(first.has_value() && first->empty());
    CHECK(!throttle.Next().has_value());
    CHECK(!throttle.Next().has_value());
    std::this_thread::sleep_for(60ms);
    const auto next = throttle.Next();
    CHECK(next.has_value());
    CHECK(next->find("2 similar warnings suppressed") != std::string::npos);
    std::this_thread::sleep_for(60ms);
    const auto quiet = throttle.Next();
    CHECK(quiet.has_value() && quiet->empty());
}

SPLIT_TEST(logging_api_error_explains_common_statuses) {
    const std::string refused = split::runtime::ApiError(401, "split changes request failed").what();
    CHECK(refused.find("HTTP 401") == 0);
    CHECK(refused.find("SDK key was refused") != std::string::npos);
    CHECK(std::string(split::runtime::ApiError(404, "x").what()).find("not found") != std::string::npos);
    CHECK(std::string(split::runtime::ApiError(200, "x").what()) == "HTTP 200: x");
    CHECK(std::string(split::runtime::ApiError(std::nullopt, "timeout").what()) == "timeout");
}

SPLIT_TEST(logging_startup_context_comes_once_before_the_first_line_when_info_is_hidden) {
    ScopedLogLevelEnv env(nullptr);
    Captured captured;
    const auto config = CapturingConfig(captured);
    auto context = std::make_shared<split::detail::StartupContext>();
    const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(config), context);
    context->SetConfiguration("Creating factory (standalone mode): sdk=\"9.9.9\"");
    logger.Info("hidden");
    logger.Warning("sync", "first problem");
    logger.Error("sync", "second problem");
    CHECK_EQ(captured.records.size(), std::size_t{3});
    if (captured.records.size() != 3) return;
    const auto& context_record = captured.records[0];
    CHECK(context_record.level == split::LogLevel::kWarning);
    CHECK_EQ(context_record.component, std::string("factory"));
    CHECK(context_record.message.find("Context for the messages that follow") == 0);
    CHECK(context_record.message.find("os=") != std::string::npos);
    CHECK(context_record.message.find("Creating factory (standalone mode): sdk=\"9.9.9\"") != std::string::npos);
    CHECK_EQ(captured.records[1].message, std::string("first problem"));
    CHECK_EQ(captured.records[2].message, std::string("second problem"));
}

// The context line and the line it precedes reach the handler in one call; a handler that throws on the context line
// must not lose the warning itself.
SPLIT_TEST(logging_handler_throwing_on_the_startup_context_still_gets_the_line) {
    ScopedLogLevelEnv env(nullptr);
    std::vector<std::string> delivered;
    split::client_side::Config config;
    config.set_log_handler([&delivered](const split::LogRecord& r) {
        if (r.message.find("Context for the messages that follow") == 0) throw std::runtime_error("handler failed");
        delivered.push_back(r.message);
    });
    auto context = std::make_shared<split::detail::StartupContext>();
    const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(config), context);
    context->SetConfiguration("Creating factory (standalone mode): sdk=\"9.9.9\"");
    logger.Warning("sync", "first problem");
    logger.Error("sync", "second problem");
    CHECK((delivered == std::vector<std::string>{"first problem", "second problem"}));
}

// A warning about the settings comes before the configuration is known: it gets the environment, and the first line
// after the configuration is set gets the configuration, each once.
SPLIT_TEST(logging_startup_context_configuration_follows_an_early_warning) {
    ScopedLogLevelEnv env(nullptr);
    Captured captured;
    const auto config = CapturingConfig(captured);
    auto context = std::make_shared<split::detail::StartupContext>();
    const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(config), context);
    logger.Warning("config", "early warning");
    context->SetConfiguration("Creating factory (standalone mode): sdk=\"9.9.9\"");
    logger.Warning("sync", "later problem");
    logger.Warning("sync", "third problem");
    CHECK_EQ(captured.records.size(), std::size_t{5});
    if (captured.records.size() != 5) return;
    CHECK(captured.records[0].message.find("Context for the messages that follow") == 0);
    CHECK(captured.records[0].message.find("os=") != std::string::npos);
    CHECK(captured.records[0].message.find("Creating factory") == std::string::npos);
    CHECK_EQ(captured.records[1].message, std::string("early warning"));
    CHECK(captured.records[2].message.find("Context for the messages that follow") == 0);
    CHECK(captured.records[2].message.find("os=") == std::string::npos);
    CHECK(captured.records[2].message.find("Creating factory (standalone mode)") != std::string::npos);
    CHECK_EQ(captured.records[3].message, std::string("later problem"));
    CHECK_EQ(captured.records[4].message, std::string("third problem"));
}

SPLIT_TEST(logging_startup_context_is_not_repeated_when_info_is_visible) {
    ScopedLogLevelEnv env(nullptr);
    Captured captured;
    auto config = CapturingConfig(captured);
    config.set_log_level(split::LogLevel::kInfo);
    const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(config),
                                                  std::make_shared<split::detail::StartupContext>());
    logger.Warning("only line");
    CHECK_EQ(captured.records.size(), std::size_t{1});
}

namespace {

std::size_t CountFailures(const Captured& captured, bool* after_context) {
    std::size_t failures = 0;
    bool context = false;
    for (const auto& r : captured.records) {
        if (r.message.find("Context for the messages that follow") == 0 && r.message.find("os=") != std::string::npos) {
            context = true;
        }
        if (r.message.find("Factory creation failed") != std::string::npos) {
            ++failures;
            if (after_context != nullptr) *after_context = context;
        }
    }
    return failures;
}

}  // namespace

// Each way of creating a factory logs a failed creation once, at the default level, after the environment.
SPLIT_TEST(logging_failed_factory_creation_is_logged_once_by_every_entry_point) {
    ScopedLogLevelEnv env(nullptr);
    {
        Captured captured;
        bool threw = false;
        try {
            split::client_side::SplitFactory factory("", "device-1", CapturingConfig(captured));
        } catch (const std::exception&) {
            threw = true;
        }
        CHECK(threw);
        bool after_context = false;
        CHECK_EQ(CountFailures(captured, &after_context), std::size_t{1});
        CHECK(after_context);
    }
    {
        Captured captured;
        const auto created = split::client_side::SplitFactory::TryCreate("", "device-1", CapturingConfig(captured));
        CHECK(!created.value.has_value());
        CHECK_EQ(CountFailures(captured, nullptr), std::size_t{1});
    }
    {
        Captured captured;
        const auto factory = split::client_side::SplitFactory::Create("", "device-1", CapturingConfig(captured));
        CHECK(factory.IsDestroyed());
        CHECK_EQ(CountFailures(captured, nullptr), std::size_t{1});
        bool consequence = false;
        for (const auto& r : captured.records) {
            if (r.message.find("This factory does nothing because its creation failed") == 0) consequence = true;
        }
        CHECK(consequence);
    }
}

std::vector<std::string> Errors(const Captured& captured) {
    std::vector<std::string> out;
    for (const auto& r : captured.records) {
        // The startup context comes at the level of the line it precedes; it is not a report of its own.
        if (r.level == split::LogLevel::kError && r.message.find("Context for the messages that follow") != 0) {
            out.push_back(r.message);
        }
    }
    return out;
}

// An argument the validation rejects is one ERROR record, which keeps the validation's own explanation.
SPLIT_TEST(logging_invalid_factory_arguments_are_one_error_with_the_reason) {
    ScopedLogLevelEnv env(nullptr);
    {
        Captured captured;
        const auto created = split::client_side::SplitFactory::TryCreate("", "device-1", CapturingConfig(captured));
        CHECK(!created.value.has_value());
        const auto errors = Errors(captured);
        CHECK_EQ(errors.size(), std::size_t{1});
        CHECK(!errors.empty() && errors[0].find("Factory creation failed") == 0 &&
              errors[0].find("you passed an empty sdk_key") != std::string::npos);
    }
    {
        Captured captured;
        const auto created = split::client_side::SplitFactory::TryCreate("some-sdk-key", "", CapturingConfig(captured));
        CHECK(!created.value.has_value());
        const auto errors = Errors(captured);
        CHECK_EQ(errors.size(), std::size_t{1});
        CHECK(!errors.empty() && errors[0].find("Factory creation failed: factory instantiation: you passed") == 0);
    }
}

#ifndef _WIN32
namespace {

// Forks, runs `body` in the child and returns its exit code (-1 when it did not exit normally).
template <typename Body>
int InChild(Body body) {
    const pid_t pid = ::fork();
    if (pid == 0) {
        ::alarm(20);
        ::_exit(body());
    }
    int status = 0;
    if (pid < 0 || ::waitpid(pid, &status, 0) != pid || !WIFEXITED(status)) return -1;
    return WEXITSTATUS(status);
}

}  // namespace

// A child created by fork() does not write the inherited startup context: another thread of the parent may have
// held its lock at the fork, and the child would then wait on it for ever. Its own lines still get through.
SPLIT_TEST(logging_startup_context_is_skipped_in_a_fork_child) {
    ScopedLogLevelEnv env(nullptr);
    Captured captured;
    const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(CapturingConfig(captured)),
                                                  std::make_shared<split::detail::StartupContext>());
    const int code = InChild([&] {
        logger.Warning("in the child");
        if (captured.records.size() != 1) return 2;
        return captured.records[0].message == "in the child" ? 0 : 3;
    });
    CHECK_EQ(code, 0);
    logger.Warning("in the parent");
    CHECK_EQ(captured.records.size(), std::size_t{2});
    CHECK(captured.records[0].message.find("Context for the messages that follow") == 0);
}

// The thread id is cached per thread, but a fork child's thread has its own id, not the parent's.
SPLIT_TEST(logging_thread_id_is_the_fork_childs_own) {
    const std::uint64_t parent = split::detail::CurrentThreadId();
    CHECK_EQ(split::detail::CurrentThreadId(), parent);
    const int code = InChild([parent] { return split::detail::CurrentThreadId() != parent ? 0 : 2; });
    CHECK_EQ(code, 0);
    CHECK_EQ(split::detail::CurrentThreadId(), parent);
}
#endif

// Factory::SetLogLevel: the level changes for every component of the factory while it runs, from kNone included.
SPLIT_TEST(logging_threshold_change_reaches_every_copy_of_the_logger) {
    ScopedLogLevelEnv env(nullptr);
    Captured captured;
    auto config = CapturingConfig(captured);
    config.set_log_level(split::LogLevel::kNone);
    const auto logger = split::detail::MakeLogger(split::client_side::SettingsOf(config));
    const auto sync = logger.WithComponent("sync");
    sync.Error("hidden");
    CHECK(captured.records.empty());
    CHECK(split::detail::LevelOf(sync.threshold()) == split::LogLevel::kNone);

    logger.SetThreshold(split::detail::ThresholdFor(split::LogLevel::kDebug));
    WriteOneOfEach(sync);
    CHECK_EQ(captured.records.size(), std::size_t{4});
    CHECK_EQ(captured.records[0].component, std::string("sync"));

    sync.SetThreshold(split::detail::ThresholdFor(split::LogLevel::kError));
    captured.records.clear();
    WriteOneOfEach(logger);
    CHECK((Levels(captured) == std::vector<split::LogLevel>{split::LogLevel::kError}));
    CHECK(split::detail::LevelOf(logger.threshold()) == split::LogLevel::kError);
}

SPLIT_TEST(logging_set_log_level_on_a_factory_wins_over_the_environment_and_writes_the_context_once) {
    ScopedLogLevelEnv env("none");
    Captured captured;
    const auto config = CapturingConfig(captured);
    const auto inner = split::detail::Inner::CreateNoOp(split::client_side::SettingsOf(config), true);
    CHECK(captured.records.empty());
    CHECK(inner->log_level() == split::LogLevel::kNone);

    inner->SetLogLevel(split::LogLevel::kWarning);
    CHECK(inner->log_level() == split::LogLevel::kWarning);
    inner->logger().Warning("first after the change");
    inner->logger().Warning("second");
    CHECK_EQ(captured.records.size(), std::size_t{3});
    CHECK(captured.records[0].message.find("Context for the messages that follow") == 0);
    CHECK_EQ(captured.records[1].message, std::string("first after the change"));

    // Lowering to INFO announces the change; raising to NONE silences everything again.
    captured.records.clear();
    inner->SetLogLevel(split::LogLevel::kInfo);
    CHECK_EQ(captured.records.size(), std::size_t{1});
    CHECK_EQ(captured.records[0].message, std::string("Log level changed from WARN to INFO."));
    inner->SetLogLevel(split::LogLevel::kNone);
    inner->logger().Error("hidden");
    CHECK_EQ(captured.records.size(), std::size_t{1});
}
