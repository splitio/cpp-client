#include <cstdint>
#include <string>

#include "check.hpp"
#include "client_side/flavor.hpp"
#include "runtime/flavor.hpp"
#include "runtime/telemetry.hpp"
#include "server_config.hpp"
#include "server_side/flavor.hpp"

using namespace split::runtime;
using split::core::Json;
using split::core::Method;

SPLIT_TEST(telemetry_buckets_match_python) {
    CHECK_EQ(LatencyBucket(0), static_cast<std::size_t>(0));
    CHECK_EQ(LatencyBucket(1000), static_cast<std::size_t>(0));
    CHECK_EQ(LatencyBucket(1001), static_cast<std::size_t>(1));
    CHECK_EQ(LatencyBucket(7481828), static_cast<std::size_t>(22));
    CHECK_EQ(LatencyBucket(INT64_MAX), static_cast<std::size_t>(22));
}

SPLIT_TEST(telemetry_usage_stats_pop_and_keep_counters) {
    TelemetryStorage t;
    t.RecordCounter(Counter::kImpressionsQueued, 3);
    t.RecordLatency(Operation::TrackCall(), 2000);
    t.RecordException(Operation::Eval(Method::kTreatments));
    t.RecordSyncError(HttpResource::kSplit, 500);
    t.RecordSyncError(HttpResource::kSplit, 500);
    t.RecordSuccessfulSync(HttpResource::kSegment, 77);
    t.RecordSyncLatency(HttpResource::kToken, 1);
    PushTelemetry ufs;
    ufs.kind = PushTelemetry::Kind::kUpdateFromSse;
    ufs.update = UpdateFromSse::kRuleBasedSegment;
    t.RecordPush(ufs);
    PushTelemetry auth;
    auth.kind = PushTelemetry::Kind::kAuthRejection;
    t.RecordPush(auth);
    for (int i = 0; i < 25; ++i) {
        PushTelemetry s;
        s.type = StreamingEventType::kOccupancyPri;
        s.data = 2;
        s.timestamp = 9;
        t.RecordPush(s);
    }
    for (int i = 0; i < 12; ++i) t.AddTag("tag" + std::to_string(i));
    Json s = t.PopUsageStats({4, 2, 10});
    CHECK(s["spC"] == 4);
    CHECK(s["iQ"] == 3);
    CHECK(s["mL"]["tr"][19] == 1);  // 2,000 ms = 2,000,000 us
    CHECK(s["mE"]["ts"] == 1);
    CHECK(s["hE"]["sp"] == Json::parse(R"({"500":2})"));
    CHECK(s["hE"]["se"] == Json::object());
    CHECK(s["lS"]["se"] == 77);
    CHECK(s["hL"]["to"][0] == 1);
    CHECK(s["ufs"] == Json::parse(R"({"sp":0,"rbs":1})"));
    CHECK(s["aR"] == 1);
    CHECK_EQ(s["sE"].size(), kMaxStreamingEvents);
    CHECK(s["sE"][0] == Json::parse(R"({"e":10,"d":2,"t":9})"));
    CHECK_EQ(s["t"].size(), kMaxTags);
    CHECK_EQ(s.size(), static_cast<std::size_t>(19));

    s = t.PopUsageStats({});
    CHECK(s["iQ"] == 3);         // counters are cumulative
    CHECK(s["lS"]["se"] == 77);  // last synchronization is kept
    CHECK(s["mL"]["tr"][19] == 0);
    CHECK(s["hE"]["sp"] == Json::object());
    CHECK(s["aR"] == 0);
    CHECK(s["sE"] == Json::array());
}

SPLIT_TEST(telemetry_config_stats_shape) {
    TelemetryStorage t;
    t.RecordBurTimeout();
    t.RecordReadyTime(120);
    RuntimeConfig config = ServerRuntimeConfig("key");
    config.impressions_mode = split::core::ImpressionsMode::kDebug;
    config.telemetry_init.flag_sets_total = 3;
    config.telemetry_init.active_factories = 1;
    const Json c = t.ConfigStats(config);
    CHECK(c["bT"] == 1);
    CHECK(c["tR"] == 120);
    CHECK(c["iM"] == 1);
    CHECK(c["rR"] == Json::parse(R"({"sp":60,"se":60,"im":300,"ev":10,"te":3600})"));
    CHECK(c["uO"]["st"] == false);
    CHECK(c["fsT"] == 3);
    CHECK(c["aF"] == 1);
    CHECK(c["sT"] == "memory");
    CHECK_EQ(c.size(), static_cast<std::size_t>(18));
}

SPLIT_TEST(telemetry_device_config_reports_membership_refresh_without_changing_server_shape) {
    TelemetryStorage telemetry;
    RuntimeConfig config = ServerRuntimeConfig("test-key");
    config.flavor = split::runtime::MakeClientSideFlavor("device-1");
    config.segments_refresh_rate = Millis(45'000);
    const Json device = telemetry.ConfigStats(config);
    CHECK(device["rR"]["ms"] == 45);
    CHECK(!device["rR"].contains("se"));
    CHECK(device["rR"].size() == 5);
    config.flavor = split::runtime::MakeServerSideFlavor();
    const Json server = telemetry.ConfigStats(config);
    CHECK(server["rR"]["se"] == 45);
    CHECK(!server["rR"].contains("ms"));
    CHECK(server["rR"].size() == 5);
}

SPLIT_TEST(telemetry_observer_records_latency_success_and_errors) {
    TelemetryStorage t;
    const auto observe = t.observer(HttpResource::kEvent);
    observe(200, 5, 1234);
    observe(503, 5, 1300);
    const Json s = t.PopUsageStats({});
    CHECK(s["lS"]["ev"] == 1234);
    CHECK(s["hE"]["ev"] == Json::parse(R"({"503":1})"));
    CHECK(s["hL"]["ev"][4] == 2);  // two 5 ms calls = 5,000 us
}
