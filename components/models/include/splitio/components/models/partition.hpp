#ifndef SPLITIO_COMPONENTS_MODELS_PARTITION_HPP
#define SPLITIO_COMPONENTS_MODELS_PARTITION_HPP

#include <string>

namespace splitio {
namespace components {
namespace models {

/// \brief  Partition represents a pair (treatment, percentage)
class Partition
{
    public:
    Partition(std::string treatment, int64_t size);
    Partition() = delete;
    ~Partition() = default;
    Partition(const Partition&) = default;
    Partition(Partition&&) noexcept = default;
    Partition& operator=(const Partition&) = delete;
    Partition& operator=(Partition&&) noexcept = default;

    /// \brief  Get the associated treatment
    ///
    /// \return const reference to the associated treatment
    const std::string& treatment() const;

    /// \brief  Get the size/percentage of the partition
    ///
    /// \return Integer size of the partition
    int64_t size() const;

    private:
    std::string treatment_;
    int64_t size_;
};

} // namespace models
} // namespace components
} // namespace splitio

#endif
