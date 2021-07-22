#include <algorithm>
#include <iterator>
#include <splitio/components/client/manager.hpp>

namespace splitio {
namespace components {
namespace client {

namespace models {

SplitView::SplitView(std::string name, std::string traffic_type_name, bool killed, int64_t cn, configs_t configs) :
    name_{std::move(name)},
    traffic_type_name_{std::move(traffic_type_name)},
    killed_{killed},
    change_number_{cn},
    configs_{std::move(configs)}
{}

const std::string& SplitView::name() const
{
    return name_;
}

const std::string& SplitView::traffic_type_name() const
{
    return traffic_type_name_;
}

bool SplitView::killed() const
{
    return killed_;
}

int64_t SplitView::change_number() const
{
    return change_number_;
}

const SplitView::configs_t& SplitView::configs() const
{
    return configs_;
}

} // namespace models

// Manager methods

models::SplitView models::SplitView::from_split(const split_ptr_t& s)
{
    return SplitView{s->name(), s->traffic_type(), s->killed(), s->change_number(), s->configs()};
}

Manager::Manager(storage_ptr_t split_storage) :
    split_storage_{std::move(split_storage)}
{}

Manager::split_name_list_t Manager::split_names() const
{
    return split_storage_->get_names();
}

models::SplitView Manager::split(const std::string& name) const
{
    auto split{split_storage_->get(name)};
    return split ? models::SplitView::from_split(split) : models::SplitView("", "", false, 0, models::SplitView::configs_t{});
}

Manager::split_view_list_t Manager::splits() const
{
    std::vector<models::SplitView> result;
    auto all{split_storage_->all()};
    std::transform(all.begin(), all.end(), std::back_inserter(result), &models::SplitView::from_split);
    return result;
}

} // namespace client
} // namespace components
} // namespace splitio
