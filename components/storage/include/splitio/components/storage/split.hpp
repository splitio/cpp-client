#ifndef SPLITIO_COMPONENTS_STORAGE_SPLIT_HPP
#define SPLITIO_COMPONENTS_STORAGE_SPLIT_HPP

#include <memory>
#include <string>
#include <vector>
#include <unordered_map>

#include <splitio/components/models/split.hpp>
#include <splitio/foundation/coreutil/anyit.hpp>

namespace splitio {
namespace components {
namespace storage {

class SplitStorage
{
    public:
    using split_t       = splitio::components::models::Split;
    using split_ptr_t   = std::shared_ptr<split_t>;

    using name_iterator_t       = std::vector<std::string>::iterator;
    using split_iterator_t      = splitio::foundation::coreutil::AnyForwardIterator<split_t>;
    using split_ptr_iterator_t  = splitio::foundation::coreutil::AnyForwardIterator<split_ptr_t>;

    SplitStorage() = default;
    virtual ~SplitStorage() = default;
    SplitStorage(const SplitStorage&) = delete;
    SplitStorage& operator=(const SplitStorage&) = delete;
    SplitStorage(SplitStorage&&) noexcept = delete;
    SplitStorage& operator=(SplitStorage&&) noexcept = delete;

    virtual split_ptr_t get(const std::string& split_name) const = 0; 
    virtual int64_t change_number() const = 0;
    virtual bool traffic_type_exists(const std::string& name) const = 0;
    virtual std::vector<std::string> get_names() const = 0;
    virtual std::vector<split_ptr_t> all() const = 0;
    virtual std::vector<std::string> get_segment_names() const = 0;
    virtual std::unordered_map<std::string, const split_ptr_t> get_many(name_iterator_t begin, name_iterator_t end) = 0;
    virtual void update_from_ptrs(split_ptr_iterator_t begin_add, split_ptr_iterator_t end_add,
            split_ptr_iterator_t begin_del, split_ptr_iterator_t end_del, int64_t cn) = 0;
    virtual void update(split_iterator_t begin_add, split_iterator_t end_add,
            split_iterator_t begin_del, split_iterator_t end_del, int64_t cn) = 0;

};

} // namespace storage
} // namespace components
} // namespace splitio

#endif
