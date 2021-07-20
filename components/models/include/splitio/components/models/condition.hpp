#ifndef SPLITIO_COMPONENTS_MODELS_CONDITION_HPP
#define SPLITIO_COMPONENTS_MODELS_CONDITION_HPP

#include <splitio/components/models/partition.hpp>
#include <splitio/components/models/matchers.hpp>
#include <string>

namespace splitio {
namespace components {
namespace models {

/// \brief  Class that bundles a series of targeting rules
class Condition
{
    public:
    using partitions_t = std::vector<Partition>;
    using matchers_t = std::vector<std::unique_ptr<Matcher>>;

    enum class Combiner
    {
        And,
    };

    enum class Type
    {
        Whitelist,
        Rollout,
    };

    /// \brief   Main Constructor
    ///
    /// \param   type       Type of condition
    /// \param   combiner   Cominer used to reduce each of the matchers involved
    /// \param   label      Label associated to this condition
    /// \param   matchers   Sequence of matchers that should be evaluated
    /// \param   partitions Partitions used for randomized bucketing
    Condition(Type type, Combiner combiner, std::string label, matchers_t&& matchers, partitions_t&& partitions);

    /// @name Special member functions
    /// @{
    ~Condition() = default;
    Condition(const Condition&) = delete;
    Condition(Condition&&) noexcept = default;
    Condition& operator=(const Condition&) = delete;
    Condition& operator=(Condition&&) noexcept = default;
    /// @}

    /// \brief  Return the combiner of this condition
    Combiner combiner() const;

    /// \brief  Return the type of this condition
    Type type() const;

    /// \brief  Return the matchers of this condition
    ///
    /// \return const reference to matchers
    const matchers_t& matchers() const;

    /// \brief  Return list of partitions
    ///
    /// \return const reference to partitions
    const partitions_t& partitions() const;

    /// \brief  Return the label of this condition
    ///
    /// \return const reference to the label string
    const std::string& label() const;

    private:
    Combiner combiner_;
    Type type_;
    std::string label_;
    matchers_t matchers_;
    partitions_t partitions_;
};

} // namespace models
} // namespace components
} // namespace splitio

#endif
