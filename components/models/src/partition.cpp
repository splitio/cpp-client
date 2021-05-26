#include <splitio/components/models/partition.hpp>

namespace splitio {
namespace components {
namespace models {

// Partition

Partition::Partition(std::string treatment, int64_t size) :
    treatment_{std::move(treatment)},
    size_{size}
{}

const std::string& Partition::treatment() const
{
    return treatment_;
}

int64_t Partition::size() const
{
    return size_;
}

} // namespace models
} // namespace components
} // namespace splitio
