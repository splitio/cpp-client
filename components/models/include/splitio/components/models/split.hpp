#ifndef SPLITIO_COMPONENTS_MODELS_SPLIT_HPP
#define SPLITIO_COMPONENTS_MODELS_SPLIT_HPP

#include <string>
#include <vector>
#include <map>

#include <splitio/components/models/condition.hpp>

namespace splitio {
namespace components {
namespace models {

/// \brief  Split model
class Split
{
    public:

    using configs_t = std::map<std::string, std::string>;
    using conditions_t = std::vector<Condition>;

    /// \brief  Types of hashing algorithms supported
    enum class BucketingAlgorithm
    {
        Legacy,
        Murmur
    };

    /// \brief  Possible status of a received split
    enum class Status
    {
        Active,
        Archived
    };

    /// \brief  Constructor
    ///
    /// \param  name                        Name of the split
    /// \param  change_number               Last timestamp when this split was updated
    /// \param  traffic_type                Traffic type of the split
    /// \param  status                      Status of the split
    /// \param  killed                      Whether the split is killed or not
    /// \param  default_treatment           Treatment to return when the split is killed
    /// \param  algo                        Hashing algorithm to use for bucketing
    /// \param  seed                        Seed to be passed to the bucketing algorithm
    /// \param  traffic_allocation          Percentage of traffic to be evaluated by this condition
    /// \param  traffic_allocation_seed     Seed used when allocating traffic
    /// \param  configs                     Raw Dynamic configs
    /// \param  conditions                  Conditions list
    Split(std::string name, int64_t change_number, std::string traffic_type, Status status,
            bool killed, std::string default_treatment, BucketingAlgorithm algo, int64_t seed,
            int64_t traffic_allocation, int64_t traffic_allocation_seed, configs_t&& configs,
            conditions_t&& conditions);

    /// @name Default/Delete Special member functions
    /// @{
    Split() = delete;
    ~Split() = default;
    Split(const Split&) = default;
    Split(Split&&) noexcept = default;
    Split& operator=(const Split&) = delete;
    Split& operator=(Split&&) = default;
    /// @}

    /// \brief  Get the name of the split
    ///
    /// \return const reference to the split name string
    const std::string& name() const;

    /// \brief  get the change number of the split
    ///
    /// \return split last modified timestamp
    int64_t change_number() const;

    /// \brief  get traffic type of the split
    ///
    /// \return const reference to the traffic type name string
    const std::string& traffic_type() const;

    /// \brief  Get the status of the split
    ///
    /// \return Status of the split
    Status status() const;

    /// \brief  Get whether the split is killed or not
    ///
    /// \return wether the split is killed
    bool killed() const;

    /// \brief  get the split default treatment
    ///
    /// \return const reference to the default treatment string
    const std::string& default_treatment() const;

    /// \brief  get the hashing algorithm
    ///
    /// \return the hashing algorithm type (enum)
    BucketingAlgorithm algo() const;

    /// \brief  The seed to use with the hashing algorithm
    ///
    /// \return the bucketing seed
    int64_t seed() const;

    /// \brief  the traffic allocation percentage of this split
    ///
    /// \return the traffic allocation number
    int64_t traffic_allocation() const;

    /// \brief  get the seed to be passed when allocating traffic
    ///
    /// \return the traffic allocation seed
    int64_t traffic_allocation_seed() const;

    /// \brief  Get the dynamic configs
    ///
    /// \return const reference to the underlying dynamic configs map
    const configs_t& configs() const;

    /// \brief  Get the conditions list of the split
    ///
    /// \return const reference to the conditions vector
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
