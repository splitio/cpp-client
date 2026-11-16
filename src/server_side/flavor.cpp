#include "server_side/flavor.hpp"

#include <limits>
#include <memory>

#include "runtime/delivery.hpp"
#include "runtime/senders.hpp"
#include "server_side/segment_definitions.hpp"

namespace split::runtime {

namespace {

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

}  // namespace

std::shared_ptr<const Flavor> MakeServerSideFlavor() { return std::make_shared<ServerSideFlavor>(); }

}  // namespace split::runtime
