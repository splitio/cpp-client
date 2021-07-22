#ifndef SPLITIO_COMPONENTS_CLIENT_MANAGER_HPP
#define SPLITIO_COMPONENTS_CLIENT_MANAGER_HPP

#include <memory>

#include <splitio/components/storage/split.hpp>
#include <splitio/components/models/split.hpp>

namespace splitio {
namespace components {
namespace client {

namespace models {

class SplitView
{
    public:

    using configs_t = components::models::Split::configs_t;
    using split_ptr_t = std::shared_ptr<components::models::Split>;

    SplitView(std::string name, std::string traffic_type_name, bool killed, int64_t cn, configs_t configs);

    static SplitView from_split(const split_ptr_t& s);

    SplitView() = delete;
    ~SplitView() = default;
    SplitView(const SplitView&) = default;
    SplitView(SplitView&&) noexcept = default;
    SplitView& operator=(const SplitView&) = default;
    SplitView& operator=(SplitView&&) = default;

    const std::string& name() const;

    const std::string& traffic_type_name() const;

    bool killed() const;

    int64_t change_number() const;

    const configs_t& configs() const;

    private:
    std::string name_;
    std::string traffic_type_name_;
    bool killed_;
    int64_t change_number_;
    configs_t configs_;
};

} // namespace models

class Manager
{
    using storage_ptr_t = std::shared_ptr<storage::SplitStorage>;
    using split_name_list_t = std::vector<std::string>;
    using split_view_list_t = std::vector<models::SplitView>;

    public:

    explicit Manager(storage_ptr_t split_storage);

    Manager() = delete;
    ~Manager() = default;
    Manager(const Manager&) = delete;
    Manager(Manager&&) noexcept = default;
    Manager& operator=(const Manager&) = delete;
    Manager& operator=(Manager&&) noexcept = default;

    split_name_list_t split_names() const;

    models::SplitView split(const std::string& name) const;

    split_view_list_t splits() const;

    private:
    storage_ptr_t split_storage_;
};

} // namespace client
} // namespace components
} // namespace splitio

#endif
