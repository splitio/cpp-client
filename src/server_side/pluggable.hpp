#ifndef SPLIT_SERVER_SIDE_PLUGGABLE_HPP_
#define SPLIT_SERVER_SIDE_PLUGGABLE_HPP_

#include <memory>
#include <optional>
#include <string>

#include "server_side/consumer.hpp"
#include "split/server_side/storage.hpp"

namespace split::runtime {

// Consumer mode over a user-supplied store, ported from `consumer/pluggable.rs` (Python
// `storage/pluggable.py`, `PluggableSenderAdapter`). Keys are optionally prefixed with
// `<prefix>.`. A wrapper has no transactions, so a batch is applied one call at a time, data
// first: a failed data write fails the batch; a failed telemetry write after it is only logged,
// so impressions and events are never written twice because of telemetry. A batch that fails
// after one of its calls succeeded throws UncertainWriteError, so it is not retried.
class PluggableBackend : public ConsumerBackend {
public:
    PluggableBackend(std::shared_ptr<StorageWrapper> wrapper, const std::optional<std::string>& prefix,
                     Logger logger = {});

    const char* StorageType() const override { return "pluggable"; }
    std::vector<std::optional<core::Flag>> Flags(const std::vector<std::string>& names) override;
    std::vector<std::optional<core::RuleBasedSegment>> RuleBasedSegments(
        const std::vector<std::string>& names) override;
    std::vector<bool> SegmentMemberships(const std::vector<std::string>& segments, const std::string& key) override;
    std::vector<std::string> FlagSetMembers(const std::vector<std::string>& sets) override;
    std::int64_t TrafficTypeCount(const std::string& traffic_type) override;
    std::vector<std::string> FlagNames() override;
    void write(const std::vector<Write>& writes) override;
    void Ping() override;

private:
    std::string key(const std::string& k) const { return prefix_ + k; }
    std::vector<std::optional<std::string>> GetMany(const std::string& tmpl, const std::vector<std::string>& names);
    void Push(const std::string& k, const std::vector<std::string>& items);
    void Increment(const std::string& k, std::int64_t delta);
    void expire(const std::string& k);
    void Telemetry(const Write& w);

    std::shared_ptr<StorageWrapper> wrapper_;
    std::string prefix_;
    Logger logger_;
};

}  // namespace split::runtime

#endif
