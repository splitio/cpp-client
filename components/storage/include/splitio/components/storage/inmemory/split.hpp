#ifndef SPLITIO_COMPONENTS_STORAGE_INMEMORY_SPLIT_HPP
#define SPLITIO_COMPONENTS_STORAGE_INMEMORY_SPLIT_HPP

#include <memory>
#include <string>
#include <vector>
#include <mutex>
#include <unordered_map>
#include <map>

#include <splitio/components/models/split.hpp>
#include <splitio/components/storage/split.hpp>

namespace splitio {
namespace components {
namespace storage {

/// \brief  In-memory implementation of a traffic-type cache
class InMemoryTrafficTypeStorage
{
    public:
    /// @name Defaulted/Deleted special member functions
    /// @{
    InMemoryTrafficTypeStorage() = default;
    ~InMemoryTrafficTypeStorage() = default;
    InMemoryTrafficTypeStorage(const InMemoryTrafficTypeStorage&) = delete;
    InMemoryTrafficTypeStorage& operator=(const InMemoryTrafficTypeStorage&) = delete;
    InMemoryTrafficTypeStorage(InMemoryTrafficTypeStorage&&) noexcept = delete;
    InMemoryTrafficTypeStorage& operator=(InMemoryTrafficTypeStorage&&) noexcept = delete;
    /// @}

    /// \brief  Check whether a specific traffic type is referenced by a cached split
    ///
    /// \param  traffic_type_name   Name of the traffic type being queried
    ///
    /// \return True if referenced. False otherwhise
    bool exists(const std::string& traffic_type_name) const;

    /// \brief  Increment the reference count for a specific traffic type
    ///
    /// \param  traffic_type_name   name of the traffic type to increment the ref count
    void inc(const std::string& traffic_type_name);

    /// \brief  Decrement the reference count for a specific traffic type
    ///
    /// \param  traffic_type_name   name of the traffic type to decrement the ref count
    void dec(const std::string& traffic_type_name);

    private:
    std::map<std::string, int64_t> traffic_types_;
    mutable std::mutex mutex_;
};


class InMemorySplitStorage : public SplitStorage
{
    public:

    /// @name Defaulted/Deleted special member functions
    /// @{
    InMemorySplitStorage() = default;
    ~InMemorySplitStorage() override = default;
    InMemorySplitStorage(const InMemorySplitStorage&) = delete;
    InMemorySplitStorage& operator=(const InMemorySplitStorage&) = delete;
    InMemorySplitStorage(InMemorySplitStorage&&) noexcept = delete;
    InMemorySplitStorage& operator=(InMemorySplitStorage&&) noexcept = delete;
    /// @}

    /// @name Overriden public api.
    ///
    /// Documentation for these methods can be found in the base class `SplitStorage`
    ///
    /// @{
    split_ptr_t get(const std::string& split_name) const override; 
    int64_t change_number() const override;
    bool traffic_type_exists(const std::string& name) const override;
    std::vector<std::string> get_names() const override;
    std::vector<split_ptr_t> all() const override;
    std::vector<std::string> get_segment_names() const override;
    std::unordered_map<std::string, const split_ptr_t> get_many(name_iterator_t begin, name_iterator_t end) override;
    void update_from_ptrs(split_ptr_iterator_t begin_add,  split_ptr_iterator_t end_add,
            split_ptr_iterator_t begin_del, split_ptr_iterator_t end_del, int64_t cn) override;
    void update(split_iterator_t begin_add, split_iterator_t end_add,
            split_iterator_t begin_del, split_iterator_t end_del, int64_t cn) override;
    /// @}

    private:
    using map_t = std::unordered_map<std::string, split_ptr_t>;

    split_ptr_t internal_get(const std::string& split_name) const; 

    InMemoryTrafficTypeStorage tts_;
    mutable std::mutex mutex_;
    map_t splits_;
    int64_t change_number_{-1};
};

} // namespace storage
} // namespace components
} // namespace splitio

#endif
