#include "runtime/flavor.hpp"

#include <cstdint>
#include <limits>
#include <memory>

#include "client_side/key_registry.hpp"
#include "runtime/delivery.hpp"
#include "runtime/senders.hpp"

namespace split::runtime {

namespace {

// Impression counts the client-side recorder keeps when a post fails and they are put back.
constexpr std::size_t kClientCountsLimit = 30'000;

// Server-side: `{"keys":[{"f":feature,"ks":[keys]}]}` to `v1/keys/ss`.
class ServerUniqueKeys final : public UniqueKeysFormat {
public:
    const char* Path() const override { return "v1/keys/ss"; }

    std::vector<core::Json> Bulks(core::UniqueKeysTracker::Keys keys, std::size_t max_bulk_size) const override {
        return UniqueKeysBulks(std::move(keys), max_bulk_size);
    }

    std::size_t Restore(const core::Json& body, core::UniqueKeysTracker& tracker) const override {
        const auto keys = body.find("keys");
        if (keys == body.end() || !keys->is_array()) return 0;
        std::size_t dropped = 0;
        for (const auto& item : *keys) {
            const auto feature = item.find("f");
            const auto members = item.find("ks");
            if (feature == item.end() || !feature->is_string() || members == item.end() || !members->is_array()) {
                continue;
            }
            std::vector<std::string> list;
            for (const auto& key : *members) {
                if (key.is_string()) list.push_back(key.get<std::string>());
            }
            dropped += tracker.Restore(feature->get<std::string>(), list);
        }
        return dropped;
    }
};

// Client-side: `{"keys":[{"k":key,"fs":[features]}]}` to `v1/keys/cs`.
class ClientUniqueKeys final : public UniqueKeysFormat {
public:
    const char* Path() const override { return "v1/keys/cs"; }

    std::vector<core::Json> Bulks(core::UniqueKeysTracker::Keys keys, std::size_t max_bulk_size) const override {
        return UniqueKeysCsBulks(keys, max_bulk_size);
    }

    std::size_t Restore(const core::Json& body, core::UniqueKeysTracker& tracker) const override {
        const auto keys = body.find("keys");
        if (keys == body.end() || !keys->is_array()) return 0;
        std::size_t dropped = 0;
        for (const auto& item : *keys) {
            const auto key = item.find("k");
            const auto features = item.find("fs");
            if (key == item.end() || !key->is_string() || features == item.end() || !features->is_array()) continue;
            const std::vector<std::string> keys_of_feature{key->get<std::string>()};
            for (const auto& feature : *features) {
                if (!feature.is_string()) continue;
                dropped += tracker.Restore(feature.get<std::string>(), keys_of_feature, core::kUniqueKeysCacheSize);
            }
        }
        return dropped;
    }
};

class ServerSideFlavor final : public Flavor {
public:
    bool Serves(const std::string&) const override { return true; }
    std::string CacheIdentity() const override { return {}; }

    bool ReportsHost() const override { return true; }
    const UniqueKeysFormat& UniqueKeys() const override { return unique_keys_; }
    const char* SegmentsRateField() const override { return "se"; }
    void AddAuthQuery(Query&) const override {}

    const char* StreamPath() const override { return "event-stream"; }
    void AddStreamQuery(Query&, const Headers&) const override {}

    RecordingLimits recording_limits() const override {
        return {core::kObserverCacheSize, std::numeric_limits<std::size_t>::max(), false};
    }

    core::AttributeRules attribute_rules() const override { return core::AttributeRules::kServer; }

    Millis DefaultPollRate() const override { return Millis(60'000); }
    bool EnforcesRateMinimums() const override { return true; }
    // A server can sit in the retry loop; the SyncTimings cap (the Go SDK's 10 minutes) applies.
    InitialSyncRetry InitialSyncRetryPolicy() const override { return {Millis::max(), false}; }

    std::shared_ptr<InMemoryStorage> MakeStorage(FlagSetsFilter filter) const override {
        return std::make_shared<InMemoryStorage>(std::move(filter));
    }

    std::unique_ptr<SegmentFeed> MakeSegmentFeed(SyncContext& sync, const HttpClient& http, const std::string& base_url,
                                                 const SdkMetadata& metadata) const override {
        return MakeSegmentDefinitions(sync, SegmentsApi(http, base_url, metadata));
    }

private:
    ServerUniqueKeys unique_keys_;
};

class ClientSideFlavor final : public Flavor {
public:
    explicit ClientSideFlavor(std::string matching_key)
        : keys_(std::make_shared<KeyRegistry>(std::move(matching_key))) {}

    bool Serves(const std::string& matching_key) const override { return keys_->Contains(matching_key); }
    // Only the first key is persisted: the cache holds one identity.
    std::string CacheIdentity() const override { return keys_->bootstrap_key(); }

    bool ReportsHost() const override { return false; }
    const UniqueKeysFormat& UniqueKeys() const override { return unique_keys_; }
    const char* SegmentsRateField() const override { return "ms"; }
    // The token must cover the membership channels of every served key.
    void AddAuthQuery(Query& query) const override {
        for (const auto& key : keys_->Keys()) query.emplace_back("users", key);
    }

    const char* StreamPath() const override { return "sse"; }
    // Client-side SDKs identify themselves in the stream URL as well as in headers.
    void AddStreamQuery(Query& query, const Headers& headers) const override {
        for (const auto& [name, value] : headers) {
            if (name == "SplitSDKVersion" || name == "SplitSDKClientKey") query.emplace_back(name, value);
        }
    }

    RecordingLimits recording_limits() const override {
        return {core::kDeviceObserverCacheSize, kClientCountsLimit, true};
    }

    // Decimals compare as numbers and a date attribute is in milliseconds, like the JS and Dart SDKs.
    core::AttributeRules attribute_rules() const override { return core::AttributeRules::kBrowser; }

    // 60 s, like the JS, Dart, Go and Java SDKs.
    Millis DefaultPollRate() const override { return Millis(60'000); }
    bool EnforcesRateMinimums() const override { return false; }
    // A device that boots before its network is up must not stay not ready for minutes once the
    // network returns: wait at most one poll period, randomized so a fleet does not retry in step.
    // The Dart client-side SDK goes further and waits one poll period after a single attempt.
    InitialSyncRetry InitialSyncRetryPolicy() const override { return {Millis(60'000), true}; }

    std::shared_ptr<InMemoryStorage> MakeStorage(FlagSetsFilter filter) const override {
        return std::make_shared<InMemoryStorage>(std::move(filter), true);
    }

    std::unique_ptr<SegmentFeed> MakeSegmentFeed(SyncContext& sync, const HttpClient& http, const std::string& base_url,
                                                 const SdkMetadata& metadata) const override {
        return MakeClientMemberships(sync, std::make_shared<MembershipsApi>(http, base_url, metadata), keys_);
    }

private:
    const std::shared_ptr<KeyRegistry> keys_;
    ClientUniqueKeys unique_keys_;
};

}  // namespace

std::shared_ptr<const Flavor> MakeServerSideFlavor() { return std::make_shared<ServerSideFlavor>(); }

std::shared_ptr<const Flavor> MakeClientSideFlavor(std::string matching_key) {
    return std::make_shared<ClientSideFlavor>(std::move(matching_key));
}

}  // namespace split::runtime
