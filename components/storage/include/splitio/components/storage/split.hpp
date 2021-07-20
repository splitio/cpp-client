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

/// \brief  Split storage abstract bae class
class SplitStorage
{
    public:
    using split_t       = splitio::components::models::Split;
    using split_ptr_t   = std::shared_ptr<split_t>;

    using name_iterator_t       = std::vector<std::string>::iterator;
    using split_iterator_t      = splitio::foundation::coreutil::AnyForwardIterator<split_t>;
    using split_ptr_iterator_t  = splitio::foundation::coreutil::AnyForwardIterator<split_ptr_t>;

    /// @name Defaulted special member functions (virtual destructor)
    /// @{
    SplitStorage() = default;
    virtual ~SplitStorage() = default;
    SplitStorage(const SplitStorage&) = delete;
    SplitStorage& operator=(const SplitStorage&) = delete;
    SplitStorage(SplitStorage&&) noexcept = delete;
    SplitStorage& operator=(SplitStorage&&) noexcept = delete;
    /// @}

    /// \brief  Get a split
    ///
    /// \param  split_name  Name of the split to try and fetch
    ///
    /// \return shared pointer to a split
    virtual split_ptr_t get(const std::string& split_name) const = 0;

    /// \brief  Get the current change number
    ///
    /// \return the latest changeNumber
    virtual int64_t change_number() const = 0;

    /// \brief  Test if a specific traffic type corresponds to any of the current splits
    ///
    /// \param  name    Name of the traffic type being searched
    ///
    /// \return true if exists. false otherwhise
    virtual bool traffic_type_exists(const std::string& name) const = 0;

    /// \brief  Get the names of all splits
    ///
    /// \return A vector with the names of all cached splits
    virtual std::vector<std::string> get_names() const = 0;

    /// \brief  Get all cached splits
    ///
    /// \return Vector of shared pointers to all cached splits
    virtual std::vector<split_ptr_t> all() const = 0;

    /// \brief  Get the names of all segments referenced by cached splits
    ///
    /// \return Vector of segment names
    virtual std::vector<std::string> get_segment_names() const = 0;

    /// \brief  Get many fetches and returns multiple splits at once
    ///
    /// \param  begin   Start of split name range
    /// \param  end     End of split name range
    ///
    /// \return unordered map of string -> split_pointer
    virtual std::unordered_map<std::string, const split_ptr_t> get_many(name_iterator_t begin, name_iterator_t end) = 0;

    /// \brief  Update the storage from a sequence of split pointers
    ///
    /// This method accepts `coreutil::AnyForwardIterator`s which hold a type-erased reference to any sort of 
    /// iterator that has forwards capabilities and points to split pointers
    ///
    /// \param  begin_add   Start of the splits-to-be-added range
    /// \param  end_add     End of the  splits-to-be-added range
    /// \param  begin_del   Start of the splits-to-be-removed range
    /// \param  end_del     End of the splits-to-be-removed range
    /// \param  cn          New change number
    virtual void update_from_ptrs(split_ptr_iterator_t begin_add, split_ptr_iterator_t end_add,
            split_ptr_iterator_t begin_del, split_ptr_iterator_t end_del, int64_t cn) = 0;

    /// \brief  Update the storage from a sequence of split values
    ///
    /// This method accepts `coreutil::AnyForwardIterator`s which hold a type-erased reference to any sort of 
    /// iterator that has forwards capabilities and points to splits
    ///
    /// \param  begin_add   Start of the splits-to-be-added range
    /// \param  end_add     End of the  splits-to-be-added range
    /// \param  begin_del   Start of the splits-to-be-removed range
    /// \param  end_del     End of the splits-to-be-removed range
    /// \param  cn          New change number
    virtual void update(split_iterator_t begin_add, split_iterator_t end_add,
            split_iterator_t begin_del, split_iterator_t end_del, int64_t cn) = 0;
};

} // namespace storage
} // namespace components
} // namespace splitio

#endif
