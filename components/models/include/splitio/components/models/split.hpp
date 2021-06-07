#ifndef SPLITIO_COMPONENTS_MODELS_SPLIT_HPP
#define SPLITIO_COMPONENTS_MODELS_SPLIT_HPP

#include <string>
#include <vector>
#include <map>

#include <splitio/components/models/condition.hpp>

namespace splitio {
namespace components {
namespace models {

class Split
{

    public:

    using configs_t = std::map<std::string, std::string>;
    using conditions_t = std::vector<Condition>;

    enum class BucketingAlgorithm
    {
        Legacy,
        Murmur
    };

    enum class Status
    {
        Active,
        Archived
    };

    Split(std::string name, int64_t change_number, std::string traffic_type, Status status,
            bool killed, std::string default_treatment, BucketingAlgorithm algo, int64_t seed,
            int64_t traffic_allocation, int64_t traffic_allocation_seed, configs_t&& configs,
            conditions_t&& conditions);

    Split() = delete;
    ~Split() = default;
    Split(const Split&) = default;
    Split(Split&&) noexcept = default;
    Split& operator=(const Split&) = delete;
    Split& operator=(Split&&) = default;

    const std::string& name() const;
    int64_t change_number() const;
    const std::string& traffic_type() const;
    Status status() const;
    bool killed() const;
    const std::string& default_treatment() const;
    BucketingAlgorithm algo() const;
    int64_t seed() const;
    int64_t traffic_allocation() const;
    int64_t traffic_allocation_seed() const;
    const configs_t& configs() const;
    const conditions_t& conditions() const;

    private:
    std::string name_;
    int64_t change_number_;
    std::string traffic_type_;
    Status status_;
    bool killed_;
    std::string default_treatment_;
    BucketingAlgorithm algo_;
    int64_t seed_;
    int64_t traffic_allocation_;
    int64_t traffic_allocation_seed_;
    configs_t configs_;
    conditions_t conditions_;
};

} // namespace models
} // namespace components
} // namespace splitio

#endif
