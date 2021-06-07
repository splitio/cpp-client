#include <splitio/components/models/split.hpp>

namespace splitio {
namespace components {
namespace models {

Split::Split(std::string name, int64_t change_number, std::string traffic_type, Status status,
            bool killed, std::string default_treatment, BucketingAlgorithm algo, int64_t seed,
            int64_t traffic_allocation, int64_t traffic_allocation_seed, configs_t&& configs,
            conditions_t&& conditions) :
    name_{std::move(name)},
    change_number_{change_number},
    traffic_type_{std::move(traffic_type)},
    status_{status},
    killed_{killed},
    default_treatment_{std::move(default_treatment)},
    algo_{algo},
    seed_{seed},
    traffic_allocation_{traffic_allocation},
    traffic_allocation_seed_{traffic_allocation_seed},
    configs_{std::move(configs)},
    conditions_{std::move(conditions)}
{}

const std::string& Split::name() const
{
    return name_;
}

int64_t Split::change_number() const
{
    return change_number_;
}

const std::string& Split::traffic_type() const
{
    return traffic_type_;
}

Split::Status Split::status() const
{
    return status_;
}

bool Split::killed() const
{
    return killed_;
}

const std::string& Split::default_treatment() const
{
    return default_treatment_;
}

Split::BucketingAlgorithm Split::algo() const
{
    return algo_;
}

int64_t Split::seed() const
{
    return seed_;
}

int64_t Split::traffic_allocation() const
{
    return traffic_allocation_;
}

int64_t Split::traffic_allocation_seed() const
{
    return traffic_allocation_seed_;
}

const Split::configs_t& Split::configs() const
{
    return configs_;
}

const Split::conditions_t& Split::conditions() const
{
    return conditions_;
}

} // namespace models
} // namespace components
} // namespace splitio
