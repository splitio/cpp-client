#include <stdexcept>
#include <string>
#include <thread>

#include <curl/curl.h>

#include "check.hpp"
#include "client_side/flavor.hpp"
#include "mock_server.hpp"
#include "runtime/api.hpp"
#include "runtime/flavor.hpp"
#include "runtime/http.hpp"
#include "server_config.hpp"

using namespace split::runtime;
using split_test::MockServer;

namespace {

const char* kKey = "sdk-key-for-tests-1234";

RuntimeConfig MakeConfig() {
    RuntimeConfig c = ServerRuntimeConfig(kKey);
    c.machine_ip = "10.1.2.3";
    c.machine_name = "test-host";
    return c;
}

}  // namespace

SPLIT_TEST(http_mask_key_keeps_last_four) {
    CHECK_EQ(MaskKey("abcdefgh1234"), std::string("****1234"));
    CHECK_EQ(MaskKey("abc"), std::string("****"));
}

SPLIT_TEST(http_url_keeps_query_order_and_encodes) {
    const Query q{{"s", "1.3"}, {"since", "-1"}, {"rbSince", "-1"}, {"sets", "a,b"}};
    CHECK_EQ(BuildUrl("https://sdk.split.io/api/", "splitChanges", q),
             std::string("https://sdk.split.io/api/splitChanges?s=1.3&since=-1&rbSince=-1&sets=a%2Cb"));
    CHECK_EQ(BuildUrl("http://localhost:1/api", "segmentChanges/a b", {}),
             std::string("http://localhost:1/api/segmentChanges/a%20b"));
    bool threw = false;
    try {
        BuildUrl("ftp://x", "p", {});
    } catch (const HttpError& e) {
        threw = e.kind() == HttpError::Kind::kConfig;
    }
    CHECK(threw);
}

SPLIT_TEST(http_scrub_hides_key_and_query) {
    CHECK_EQ(ScrubQuery("error for url (http://h/event-stream?accessToken=abc)"),
             std::string("error for url (http://h/event-stream?<redacted>)"));
    CHECK(ScrubKey(std::string("with ") + kKey, kKey).find(kKey) == std::string::npos);
}

SPLIT_TEST(http_device_path_keeps_special_and_dot_keys_in_one_component) {
    MockServer server([](const split_test::Request&) { return split_test::Response{200, "{}"}; });
    const HttpClient http(MakeConfig());
    const std::vector<std::pair<std::string, std::string>> targets{
        {"a/b %?#", "a%2Fb%20%25%3F%23"}, {".", "%2E"}, {"..", "%2E%2E"}, {"caf\xC3\xA9", "caf%C3%A9"}};
    for (const auto& target : targets) {
        CHECK_EQ(http.GetPath(server.Url() + "/api", {"memberships", target.first}, {}, {}).status, 200L);
    }
    const auto requests = server.requests();
    CHECK_EQ(requests.size(), targets.size());
    for (std::size_t i = 0; i < requests.size() && i < targets.size(); ++i) {
        CHECK_EQ(requests[i].raw_path, "/api/memberships/" + targets[i].second);
        CHECK_EQ(requests[i].path, "/api/memberships/" + targets[i].first);
    }
}

SPLIT_TEST(http_metadata_skips_machine_when_ip_unknown) {
    RuntimeConfig c = ServerRuntimeConfig(kKey);
    c.ip_addresses_enabled = false;
    const auto meta = SdkMetadata::FromConfig(c);
    CHECK_EQ(meta.machine_name, std::string("NA"));
    CHECK_EQ(meta.headers().size(), static_cast<std::size_t>(1));
    c.ip_addresses_enabled = true;
    c.machine_ip = "10.0.0.8";
    CHECK_EQ(SdkMetadata::FromConfig(c).machine_name, std::string("ip-10-0-0-8"));
    c.machine_name = "host";
    CHECK_EQ(SdkMetadata::FromConfig(c).machine_name, std::string("host"));
    c.machine_name.reset();
    c.machine_ip = "unknown";
    CHECK_EQ(SdkMetadata::FromConfig(c).machine_name, std::string("unknown"));
    CHECK_EQ(SdkMetadata::FromConfig(c).headers().size(), static_cast<std::size_t>(1));
}

SPLIT_TEST(http_sends_sdk_headers_and_keeps_reserved_ones) {
    MockServer server([](const split_test::Request&) { return split_test::Response{200, "{}"}; });
    RuntimeConfig c = MakeConfig();
    c.header_hook = [] { return std::map<std::string, std::string>{{"X-Custom", "yes"}, {"Authorization", "evil"}}; };
    const HttpClient http(c);
    const auto meta = SdkMetadata::FromConfig(c);
    const auto res = http.Get(server.Url() + "/api", "splitChanges", {{"since", "-1"}}, meta.headers());
    CHECK_EQ(res.status, 200L);
    const auto reqs = server.requests();
    CHECK_EQ(reqs.size(), static_cast<std::size_t>(1));
    if (reqs.empty()) return;
    const auto& r = reqs[0];
    CHECK_EQ(r.path, std::string("/api/splitChanges"));
    CHECK_EQ(r.header("authorization"), std::string("Bearer ") + kKey);
    CHECK_EQ(r.header("x-custom"), std::string("yes"));
    CHECK_EQ(r.header("splitsdkversion"), c.sdk_version);
    CHECK_EQ(r.header("splitsdkmachineip"), std::string("10.1.2.3"));
    CHECK_EQ(r.header("splitsdkmachinename"), std::string("test-host"));
    CHECK(r.header("accept-encoding").find("gzip") != std::string::npos);
    CHECK(r.header("expect").empty());
}

SPLIT_TEST(http_post_sends_the_json_body) {
    MockServer server([](const split_test::Request&) { return split_test::Response{202, ""}; });
    const HttpClient http(MakeConfig());
    const auto res = http.Post(server.Url(), "testImpressions/bulk", "[{\"f\":\"x\"}]", {});
    CHECK_EQ(res.status, 202L);
    const auto reqs = server.requests();
    CHECK(!reqs.empty() && reqs[0].method == "POST" && reqs[0].body == "[{\"f\":\"x\"}]");
    CHECK(!reqs.empty() && reqs[0].header("content-type") == "application/json");
}

// libcurl turns a followed 301/302/303 on a POST into a GET, and the 200 that answers it would count as delivered
// while the body was never received. A POST is therefore never redirected: the 3xx is the result.
SPLIT_TEST(http_post_is_not_redirected_but_get_is) {
    MockServer server([](const split_test::Request& r) {
        if (r.path == "/moved") {
            split_test::Response moved{302, ""};
            moved.headers["Location"] = "/target";
            return moved;
        }
        return split_test::Response{200, "{}"};
    });
    const HttpClient http(MakeConfig());
    const auto posted = http.Post(server.Url(), "moved", "[{\"f\":\"x\"}]", {});
    CHECK_EQ(posted.status, 302L);
    CHECK(server.Requests("/target").empty());
    CHECK_EQ(http.Get(server.Url(), "moved", {}, {}).status, 200L);
    const auto targets = server.Requests("/target");
    CHECK_EQ(targets.size(), static_cast<std::size_t>(1));
    CHECK(!targets.empty() && targets[0].method == "GET");
}

// A followed GET redirect stays within http(s): a Location with another scheme is refused. (The https to http
// refusal uses the same option, REDIR_PROTOCOLS, and cannot be shown here: the mock server speaks no TLS.)
SPLIT_TEST(http_get_redirect_to_another_protocol_is_refused_and_same_scheme_redirect_works) {
    MockServer server([](const split_test::Request& r) {
        if (r.path == "/ftp" || r.path == "/file") {
            split_test::Response moved{302, ""};
            moved.headers["Location"] = r.path == "/ftp" ? "ftp://127.0.0.1:1/x" : "file:///etc/hosts";
            return moved;
        }
        if (r.path == "/ok") {
            split_test::Response moved{302, ""};
            moved.headers["Location"] = "/target";
            return moved;
        }
        return split_test::Response{200, "{}"};
    });
    const HttpClient http(MakeConfig());
    for (const char* path : {"ftp", "file"}) {
        bool refused = false;
        try {
            http.Get(server.Url(), path, {}, {});
        } catch (const HttpError& e) {
            refused = e.kind() == HttpError::Kind::kTransport;
        }
        CHECK(refused);
    }
    CHECK_EQ(http.Get(server.Url(), "ok", {}, {}).status, 200L);
}

// libcurl selects pins once, for the first URL, so a followed redirect from an unpinned host to a pinned one would
// connect without that host's pins. With any pin configured, a GET redirect is returned instead of followed.
SPLIT_TEST(http_redirects_are_not_followed_while_public_key_pins_are_configured) {
    MockServer server([](const split_test::Request& r) {
        if (r.path == "/moved") {
            split_test::Response moved{302, ""};
            moved.headers["Location"] = "/target";
            return moved;
        }
        return split_test::Response{200, "{}"};
    });
    RuntimeConfig config = MakeConfig();
    config.tls.pinned_public_keys["pinned.example.com"] = {"sha256//AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="};
    const HttpClient http(config);
    CHECK_EQ(http.Get(server.Url(), "moved", {}, {}).status, 302L);
    CHECK(server.Requests("/target").empty());
}

SPLIT_TEST(http_device_response_limit_accepts_boundary_and_rejects_oversized_response) {
    MockServer server([](const split_test::Request& request) {
        return split_test::Response{200, std::string(request.path == "/exact" ? 16 : 17, 'x')};
    });
    auto c = MakeConfig();
    c.max_response_bytes = 16;
    CHECK_EQ(HttpClient(c).Get(server.Url(), "exact", {}, {}).body.size(), static_cast<std::size_t>(16));
    bool rejected = false;
    try {
        HttpClient(c).Get(server.Url(), "oversized", {}, {});
    } catch (const HttpError& e) {
        rejected = e.kind() == HttpError::Kind::kTransport;
        CHECK(std::string(e.what()).find("response limit") != std::string::npos);
    }
    CHECK(rejected);
    c.max_response_bytes.reset();
    CHECK_EQ(HttpClient(c).Get(server.Url(), "oversized", {}, {}).body.size(), static_cast<std::size_t>(17));
}

SPLIT_TEST(http_device_response_limit_applies_after_gzip_decompression) {
    // A 26-byte gzip body expands to 512 bytes. The wire size must not bypass the cap.
    static constexpr char kGzip[] =
        "\x1f\x8b\x08\x00\x00\x00\x00\x00\x02\xff\xab\xa8\x18"
        "\x05\x23\x19\x00\x00\x5d\x6d\x0b\x3b\x00\x02\x00\x00";
    MockServer server([](const split_test::Request&) {
        split_test::Response response{200, std::string(kGzip, sizeof(kGzip) - 1)};
        response.headers.emplace("Content-Encoding", "gzip");
        return response;
    });
    auto c = MakeConfig();
    c.max_response_bytes = 512;
    CHECK_EQ(HttpClient(c).Get(server.Url(), "compressed", {}, {}).body, std::string(512, 'x'));
    c.max_response_bytes = 511;
    bool rejected = false;
    try {
        HttpClient(c).Get(server.Url(), "compressed", {}, {});
    } catch (const HttpError& e) {
        rejected = e.kind() == HttpError::Kind::kTransport;
        CHECK(std::string(e.what()).find("response limit") != std::string::npos);
    }
    CHECK(rejected);
}

SPLIT_TEST(http_device_rejects_zero_response_limit_and_never_sends_machine_identifiers) {
    auto c = MakeConfig();
    c.flavor = split::runtime::MakeClientSideFlavor("device-1");
    const auto metadata = SdkMetadata::FromConfig(c);
    CHECK_EQ(metadata.machine_name, std::string("NA"));
    CHECK_EQ(metadata.machine_ip, std::string("NA"));
    CHECK_EQ(metadata.headers().size(), static_cast<std::size_t>(1));
    c.max_response_bytes = 0;
    bool rejected = false;
    try {
        const HttpClient http(c);
    } catch (const HttpError& e) {
        rejected = e.kind() == HttpError::Kind::kConfig;
    }
    CHECK(rejected);
}

SPLIT_TEST(http_transport_error_names_cause_and_scrubs_key) {
    RuntimeConfig c = MakeConfig();
    c.connect_timeout = Millis(500);
    const HttpClient http(c);
    std::string message;
    try {
        http.Post("http://127.0.0.1:" + std::to_string(split_test::ClosedPort()), "api", "{}", {});
    } catch (const HttpError& e) {
        CHECK(e.kind() == HttpError::Kind::kTransport);
        message = e.what();
    }
    CHECK(!message.empty());
    CHECK(message.find(kKey) == std::string::npos);
}

SPLIT_TEST(http_read_timeout_fails_a_stalled_response) {
    MockServer server([](const split_test::Request&) { return split_test::Response{200, "{}", 2500}; });
    RuntimeConfig c = MakeConfig();
    c.read_timeout = Millis(500);
    bool timed_out = false;
    try {
        HttpClient(c).Get(server.Url(), "slow", {}, {});
    } catch (const HttpError& e) {
        timed_out = e.kind() == HttpError::Kind::kTransport;
    }
    CHECK(timed_out);
}

SPLIT_TEST(http_observer_sees_status_and_latency) {
    MockServer server([](const split_test::Request&) { return split_test::Response{500, "x"}; });
    long seen = 0;
    const HttpClient http = HttpClient(MakeConfig()).Observed([&](long status, std::int64_t latency, std::int64_t) {
        seen = latency >= 0 ? status : -1;
    });
    CHECK_EQ(http.Get(server.Url(), "x", {}, {}).status, 500L);
    CHECK_EQ(seen, 500L);
}

SPLIT_TEST(http_rejects_unsafe_urls_without_echoing_them) {
    for (const auto& url : {"https://user:fixture@example.com", "https://example.com?fixture=value",
                            "https://example.com/#fixture", "https://example.com/\nfixture", "https:///"}) {
        bool rejected = false;
        try {
            BuildUrl(url, "test", {});
        } catch (const HttpError& e) {
            rejected = e.kind() == HttpError::Kind::kConfig;
            CHECK(std::string(e.what()).find("fixture") == std::string::npos);
        }
        CHECK(rejected);
    }
}

SPLIT_TEST(http_rejects_header_injection_and_invalid_names) {
    for (const auto& suffix : {std::string("\r\nInjected: yes"), std::string("\0hidden", 7)}) {
        auto c = MakeConfig();
        c.sdk_key += suffix;
        bool rejected = false;
        try {
            HttpClient http(c);
        } catch (const HttpError& e) {
            rejected = e.kind() == HttpError::Kind::kConfig;
            CHECK(std::string(e.what()).find(kKey) == std::string::npos);
        }
        CHECK(rejected);
    }
    MockServer server([](const split_test::Request&) { return split_test::Response{200, "{}"}; });
    auto c = MakeConfig();
    c.header_hook = [] {
        return std::map<std::string, std::string>{{"Authorization ", "wrong"},
                                                  {"X-Bad: fake", "wrong"},
                                                  {"X-Null", std::string("yes\0no", 6)},
                                                  {"X-Good", "yes"}};
    };
    CHECK_EQ(HttpClient(c).Get(server.Url(), "test", {}, {}).status, 200L);
    const auto requests = server.requests();
    CHECK_EQ(requests.size(), std::size_t(1));
    if (requests.empty()) return;
    CHECK_EQ(requests[0].header("authorization"), std::string("Bearer ") + kKey);
    CHECK(requests[0].header("x-bad").empty());
    CHECK(requests[0].header("x-null").empty());
    CHECK_EQ(requests[0].header("x-good"), std::string("yes"));
}

SPLIT_TEST(http_stream_contains_throwing_callbacks) {
    MockServer server([](const split_test::Request&) { return split_test::Response{200, "data: test\n\n"}; });
    const HttpClient http(MakeConfig());
    const auto result = http.Stream(server.Url(), "stream", {}, {}, Millis(1000),
                                    [](std::string_view) -> bool { throw std::runtime_error("fixture"); }, {});
    CHECK(result.reason == StreamEnd::Reason::kCaller);
    CHECK_EQ(result.status, 200L);
}

namespace {

// Answers with one byte every 30 ms, for `count` bytes: always faster than the 1 byte/s low-speed guard.
split_test::Response Dripping(int count) {
    split_test::Response res{200};
    res.stream = [count](const split_test::Writer& write) {
        for (int i = 0; i < count; ++i) {
            if (!write(" ")) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
    };
    return res;
}

}  // namespace

// The low-speed guard never fires on a server that keeps sending slowly; the overall limit ends the request.
SPLIT_TEST(http_request_that_drips_forever_ends_at_the_overall_request_timeout) {
    MockServer server([](const split_test::Request&) { return Dripping(100000); });
    auto c = MakeConfig();
    c.request_timeout = Millis(400);
    const auto start = std::chrono::steady_clock::now();
    bool failed = false;
    try {
        HttpClient(c).Get(server.Url(), "drip", {}, {});
    } catch (const HttpError& e) {
        failed = e.kind() == HttpError::Kind::kTransport;
    }
    const auto took = std::chrono::steady_clock::now() - start;
    CHECK(failed);
    CHECK(took < std::chrono::seconds(3));
}

// A transfer that finishes inside the limit is untouched, and the default limit is far above the read timeout.
SPLIT_TEST(http_request_that_finishes_inside_the_overall_request_timeout_succeeds) {
    MockServer server([](const split_test::Request&) { return Dripping(10); });
    auto c = MakeConfig();
    c.request_timeout = Millis(5000);
    CHECK_EQ(HttpClient(c).Get(server.Url(), "drip", {}, {}).status, 200L);
    c.request_timeout.reset();
    CHECK_EQ(HttpClient(c).Get(server.Url(), "drip", {}, {}).status, 200L);
}

// The streaming connection is meant to stay open, so the overall limit does not apply to it.
SPLIT_TEST(http_stream_is_not_cut_by_the_overall_request_timeout) {
    MockServer server([](const split_test::Request&) { return Dripping(40); });
    auto c = MakeConfig();
    c.request_timeout = Millis(300);
    std::size_t bytes = 0;
    const auto start = std::chrono::steady_clock::now();
    const auto result = HttpClient(c).Stream(server.Url(), "stream", {}, {}, Millis(2000),
                                             [&](std::string_view chunk) {
                                                 bytes += chunk.size();
                                                 return true;
                                             },
                                             {});
    CHECK(result.reason == StreamEnd::Reason::kClosed);
    CHECK_EQ(bytes, std::size_t(40));
    CHECK(std::chrono::steady_clock::now() - start > std::chrono::milliseconds(900));
}

SPLIT_TEST(http_client_supports_concurrent_requests) {
    MockServer server([](const split_test::Request&) { return split_test::Response{200, "{}"}; });
    const HttpClient http(MakeConfig());
    std::atomic<int> passed{0};
    std::vector<std::thread> workers;
    for (int i = 0; i < 6; ++i) {
        workers.emplace_back([&] {
            for (int j = 0; j < 5; ++j) {
                try {
                    if (http.Get(server.Url(), "test", {}, {}).status == 200L) ++passed;
                } catch (...) {
                }
            }
        });
    }
    for (auto& worker : workers) worker.join();
    CHECK_EQ(passed.load(), 30);
}

SPLIT_TEST(http_callback_errors_are_safe_transport_failures) {
    auto c = MakeConfig();
    c.header_hook = []() -> std::map<std::string, std::string> { throw std::runtime_error("fixture-private-data"); };
    try {
        HttpClient(c).Get("http://127.0.0.1:1", "test", {}, {});
        CHECK(false);
    } catch (const HttpError& e) {
        CHECK(e.kind() == HttpError::Kind::kTransport);
        CHECK(std::string(e.what()).find("fixture-private-data") == std::string::npos);
    }
    c.header_hook = {};
    c.proxy = ProxyConfig{"http://127.0.0.1:1", std::nullopt,
                          []() -> std::string { throw std::runtime_error("fixture-private-data"); }};
    try {
        HttpClient(c).Get("http://127.0.0.1:1", "test", {}, {});
        CHECK(false);
    } catch (const HttpError& e) {
        CHECK(e.kind() == HttpError::Kind::kTransport);
        CHECK(std::string(e.what()).find("fixture-private-data") == std::string::npos);
    }
}

SPLIT_TEST(auth_errors_never_echo_response_bodies) {
    for (const int status : {200, 401}) {
        MockServer server(
            [status](const split_test::Request&) { return split_test::Response{status, "fixture-private-data"}; });
        auto c = MakeConfig();
        try {
            AuthApi(HttpClient(c), server.Url(), SdkMetadata::FromConfig(c)).Authenticate();
            CHECK(false);
        } catch (const ApiError& e) {
            CHECK(std::string(e.what()).find("fixture-private-data") == std::string::npos);
        }
    }
}

// A host whose pins are all unusable fails the request; it never connects unpinned.
SPLIT_TEST(http_request_to_a_host_with_unusable_pins_fails_instead_of_going_unpinned) {
    auto c = MakeConfig();
    c.tls.pinned_public_keys["127.0.0.1"] = {"", "a;b"};
    bool refused = false;
    try {
        HttpClient(c).Get("https://127.0.0.1:9/api", "x", {}, {});
    } catch (const HttpError& e) {
        refused = e.kind() == HttpError::Kind::kConfig;
    }
    CHECK(refused);
}

// A custom CA bundle is either enforced or refused, never silently ignored: the Secure Transport backend
// would trust the system store instead, so it answers with a configuration error.
SPLIT_TEST(http_custom_ca_is_refused_where_the_backend_would_ignore_it) {
    const curl_version_info_data* info = curl_version_info(CURLVERSION_NOW);
    if (info == nullptr || info->ssl_version == nullptr ||
        std::string(info->ssl_version).find("SecureTransport") == std::string::npos) {
        return;
    }
    auto c = MakeConfig();
    c.tls.ca_pem = "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n";
    bool refused = false;
    try {
        HttpClient(c).Get("https://127.0.0.1:9/api", "x", {}, {});
    } catch (const HttpError& e) {
        refused = e.kind() == HttpError::Kind::kConfig;
    }
    CHECK(refused);
}
