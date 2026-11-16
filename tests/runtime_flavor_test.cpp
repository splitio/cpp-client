// The two flavours answer, in one place, every question where the server-side and client-side SDKs
// differ. These tests pin each answer, so a change to either product shows up here first.
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "check.hpp"
#include "client_side/flavor.hpp"
#include "core/impressions.hpp"
#include "runtime/flavor.hpp"
#include "runtime/senders.hpp"
#include "server_side/flavor.hpp"

using namespace split::runtime;
using split::core::Json;
using split::core::UniqueKeysTracker;

namespace {

const Headers kHeaders{{"Accept", "text/event-stream"},
                       {"SplitSDKVersion", "cpp-1"},
                       {"SplitSDKClientKey", "abcd"},
                       {"SplitSDKMachineIP", "10.0.0.1"}};

}  // namespace

SPLIT_TEST(flavor_server_side_serves_every_key_and_reports_the_host) {
    const auto flavor = MakeServerSideFlavor();
    CHECK(flavor->Serves("anyone"));
    CHECK(flavor->Serves(""));
    CHECK(flavor->CacheIdentity().empty());
    CHECK(flavor->ReportsHost());
    CHECK_EQ(std::string(flavor->SegmentsRateField()), std::string("se"));
}

SPLIT_TEST(flavor_client_side_serves_only_its_key_and_hides_the_host) {
    const auto flavor = MakeClientSideFlavor("device-1");
    CHECK(flavor->Serves("device-1"));
    CHECK(!flavor->Serves("device-2"));
    CHECK(!flavor->Serves(""));
    CHECK_EQ(flavor->CacheIdentity(), std::string("device-1"));
    CHECK(!flavor->ReportsHost());
    CHECK_EQ(std::string(flavor->SegmentsRateField()), std::string("ms"));
}

SPLIT_TEST(flavor_attribute_rules_follow_the_product) {
    // The server-side SDK keeps the rules of the server SDKs (and of the shared conformance suite).
    CHECK(MakeServerSideFlavor()->attribute_rules() == split::core::AttributeRules::kServer);
    // The client-side SDK reads attributes as the browser SDK does: decimals as numbers, dates in milliseconds.
    CHECK(MakeClientSideFlavor("device-1")->attribute_rules() == split::core::AttributeRules::kBrowser);
}

SPLIT_TEST(flavor_polling_default_and_first_sync_retry_follow_the_product) {
    const auto server = MakeServerSideFlavor();
    CHECK(server->DefaultPollRate() == Millis(60'000));
    CHECK(!server->InitialSyncRetryPolicy().jitter);
    // No cap of its own: the SyncTimings value (10 minutes) applies.
    CHECK(server->InitialSyncRetryPolicy().max_wait == Millis::max());

    const auto client = MakeClientSideFlavor("device-1");
    CHECK(client->DefaultPollRate() == Millis(60'000));
    CHECK(client->InitialSyncRetryPolicy().jitter);
    CHECK(client->InitialSyncRetryPolicy().max_wait == Millis(60'000));
}

SPLIT_TEST(flavor_streaming_path_and_parameters_follow_the_product) {
    const auto server = MakeServerSideFlavor();
    CHECK_EQ(std::string(server->StreamPath()), std::string("event-stream"));
    Query auth;
    server->AddAuthQuery(auth);
    CHECK(auth.empty());
    Query stream;
    server->AddStreamQuery(stream, kHeaders);
    CHECK(stream.empty());

    const auto client = MakeClientSideFlavor("device-1");
    CHECK_EQ(std::string(client->StreamPath()), std::string("sse"));
    client->AddAuthQuery(auth);
    CHECK(auth == (Query{{"users", "device-1"}}));
    // Only the identifying headers move into the URL.
    client->AddStreamQuery(stream, kHeaders);
    CHECK(stream == (Query{{"SplitSDKVersion", "cpp-1"}, {"SplitSDKClientKey", "abcd"}}));
}

SPLIT_TEST(flavor_recording_limits_are_bounded_for_devices_only) {
    const auto server = MakeServerSideFlavor()->recording_limits();
    const auto client = MakeClientSideFlavor("d")->recording_limits();
    CHECK_EQ(server.observer_cache_size, split::core::kObserverCacheSize);
    CHECK_EQ(client.observer_cache_size, split::core::kDeviceObserverCacheSize);
    CHECK(client.observer_cache_size < server.observer_cache_size);
    CHECK(client.restored_counts_limit < server.restored_counts_limit);
    CHECK(client.bounds_failed_events_by_size);
    CHECK(!server.bounds_failed_events_by_size);
}

SPLIT_TEST(flavor_creates_storage_for_its_product) {
    const auto server = MakeServerSideFlavor()->MakeStorage({});
    CHECK(!server->snapshot()->client_side());
    const auto client = MakeClientSideFlavor("device-1")->MakeStorage({});
    CHECK(client->snapshot()->client_side());
}

SPLIT_TEST(flavor_server_unique_keys_go_to_the_server_endpoint_grouped_by_feature) {
    const auto flavor = MakeServerSideFlavor();  // The format lives as long as the flavor.
    const UniqueKeysFormat& format = flavor->UniqueKeys();
    CHECK_EQ(std::string(format.Path()), std::string("v1/keys/ss"));
    const auto bulks = format.Bulks({{"f", {"k"}}}, 10);
    CHECK_EQ(bulks.size(), static_cast<std::size_t>(1));
    CHECK(bulks.front() == Json::parse(R"({"keys":[{"f":"f","ks":["k"]}]})"));

    UniqueKeysTracker tracker(100);
    CHECK_EQ(format.Restore(bulks.front(), tracker), static_cast<std::size_t>(0));
    CHECK_EQ(tracker.Size(), static_cast<std::size_t>(1));
    // Bodies of the other shape, and garbage, are ignored.
    CHECK_EQ(format.Restore(Json::parse(R"({"keys":[{"k":"x","fs":["f"]}]})"), tracker), static_cast<std::size_t>(0));
    CHECK_EQ(format.Restore(Json::parse(R"({"keys":"nope"})"), tracker), static_cast<std::size_t>(0));
    CHECK_EQ(tracker.Size(), static_cast<std::size_t>(1));
}

SPLIT_TEST(flavor_client_unique_keys_go_to_the_client_endpoint_grouped_by_key) {
    const auto flavor = MakeClientSideFlavor("device-1");
    const UniqueKeysFormat& format = flavor->UniqueKeys();
    CHECK_EQ(std::string(format.Path()), std::string("v1/keys/cs"));
    const auto bulks = format.Bulks({{"f", {"device-1"}}}, 10);
    CHECK_EQ(bulks.size(), static_cast<std::size_t>(1));
    CHECK(bulks.front() == Json::parse(R"({"keys":[{"k":"device-1","fs":["f"]}]})"));

    UniqueKeysTracker tracker(100);
    CHECK_EQ(format.Restore(bulks.front(), tracker), static_cast<std::size_t>(0));
    CHECK_EQ(tracker.Size(), static_cast<std::size_t>(1));
    CHECK_EQ(format.Restore(Json::parse(R"({"keys":[{"f":"x","ks":["k"]}]})"), tracker), static_cast<std::size_t>(0));
    CHECK_EQ(format.Restore(Json::parse(R"([])"), tracker), static_cast<std::size_t>(0));
    CHECK_EQ(tracker.Size(), static_cast<std::size_t>(1));
}
