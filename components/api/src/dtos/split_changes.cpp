#include <splitio/components/api/dtos/split_changes.hpp>

namespace splitio {
namespace components {
namespace api {
namespace dtos {

SplitChangesDTO::SplitChangesDTO(splits_t&& splits, int64_t since, int64_t till) :
    splits_{std::move(splits)},
    since_{since},
    till_{till}
{}

SplitChangesDTO::splits_t& SplitChangesDTO::splits()
{
    return splits_;
}

int64_t SplitChangesDTO::since() const
{
    return since_;
}

int64_t SplitChangesDTO::till() const
{
    return till_;
}

} // namespace dtos
} // namespace api
} // namespace components
} // namespace splitio
