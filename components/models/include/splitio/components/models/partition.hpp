#ifndef SPLITIO_COMPONENTS_MODELS_PARTITION_HPP
#define SPLITIO_COMPONENTS_MODELS_PARTITION_HPP

#include <string>

namespace splitio {
namespace components {
namespace models {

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

    const std::string& treatment() const;
    int64_t size() const;

    private:
    std::string treatment_;
    int64_t size_;
};

} // namespace models
} // namespace components
} // namespace splitio

#endif
