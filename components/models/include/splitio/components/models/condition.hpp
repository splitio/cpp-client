#ifndef SPLITIO_COMPONENTS_MODELS_CONDITION_HPP
#define SPLITIO_COMPONENTS_MODELS_CONDITION_HPP

#include <splitio/components/models/partition.hpp>
#include <splitio/components/models/matchers.hpp>
#include <string>

namespace splitio {
namespace components {
namespace models {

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

    Condition(Type type, Combiner combiner, std::string label, matchers_t&& matchers, partitions_t&& partitions);
    ~Condition() = default;
    Condition(const Condition&) = delete;
    Condition(Condition&&) noexcept = default;
    Condition& operator=(const Condition&) = delete;
    Condition& operator=(Condition&&) noexcept = default;

    Combiner combiner() const;
    Type type() const;
    const matchers_t& matchers() const;
    const partitions_t& partitions() const;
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
