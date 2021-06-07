#include <splitio/components/models/condition.hpp>

namespace splitio {
namespace components {
namespace models {

Condition::Condition(Type type, Combiner combiner, std::string label, matchers_t&& matchers, partitions_t&& partitions) :
    type_{type},
    combiner_{combiner},
    label_{std::move(label)},
    matchers_{std::move(matchers)},
    partitions_{std::move(partitions)}
{}

Condition::Combiner Condition::combiner() const
{
    return combiner_;
}

Condition::Type Condition::type() const
{
    return type_;
}

const Condition::matchers_t& Condition::matchers() const
{
    return matchers_;
}
const Condition::partitions_t& Condition::partitions() const
{
    return partitions_;
}
const std::string& Condition::label() const
{
    return label_;
}

} // namespace models
} // namespace components
} // namespace splitio
