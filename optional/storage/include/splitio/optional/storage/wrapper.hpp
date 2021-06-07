#ifndef SPLITIO_COMPONENTS_STORAGE_ADAPTER_WRAPPER_SPLIT_HPP
#define SPLITIO_COMPONENTS_STORAGE_ADAPTER_WRAPPER_SPLIT_HPP

#include <string>
#include <type_traits>

namespace splitio {
namespace optional {
namespace storage {

namespace traits {

template<bool V> class PipelineSupportTag
{
    public:
    static constexpr const bool Value = V;
};

template<typename UserStorageAdapter, bool HasPipelineSupport>
class PipelineType
{
    public:
    using type = UserStorageAdapter;
};

template<typename UserStorageAdapter>
class PipelineType<UserStorageAdapter, true>
{
    public:
    using type = typename UserStorageAdapter::pipeline_t;
};

}; // namespace traits


template<typename UserStorageAdapter>
class UserAdapterWrapper
{
    using pipeline_support_t = traits::PipelineSupportTag<UserStorageAdapter::HasPipelineSupport>;

    public:
    using pipeline_t = typename traits::PipelineType<UserStorageAdapter, pipeline_support_t::Value>::type;

    template<typename ...Args>
    explicit UserAdapterWrapper(Args&&... args) :
        adapter_{std::forward<Args>(args)...}
    {}

    ~UserAdapterWrapper() = default;
    UserAdapterWrapper() = delete;
    UserAdapterWrapper(const UserAdapterWrapper&) = delete;
    UserAdapterWrapper(UserAdapterWrapper&&)  noexcept = delete;
    UserAdapterWrapper& operator=(const UserAdapterWrapper&) = delete;
    UserAdapterWrapper& operator=(UserAdapterWrapper&&)  noexcept = delete;

    std::string get(const std::string& key)
    {
        return adapter_.get(key);
    }

    std::string get_keys_by_prefix(const std::string& prefix)
    {
        return adapter_.get_keys_by_prefix(prefix);
    }

    std::string get_many(const std::string& json_list)
    {
        return adapter_.get_many(json_list);
    }

    void set_many(const std::string& json_map)
    {
        adapter_.set_many(json_map);
    }

    void del_many(const std::string& json_list)
    {
        adapter_.del_many(json_list);
    }

    void incrby(const std::string& key, int64_t how_much)
    {
        adapter_.incrby(key, how_much);
    }

    template<typename Callable>
    void execute_in_pipeline(Callable&& callable)
    {
        handle_pipeline_request(std::forward<Callable>(callable), pipeline_support_t{});
    }

    UserStorageAdapter& adapter()
    {
        return adapter_;
    }

    private:

    template<typename Callable>
    void handle_pipeline_request(Callable&& callable, traits::PipelineSupportTag<true>)
    {
        auto pipeline{adapter_.pipeline()};
        callable(pipeline);
        adapter_.execute_pipeline(pipeline);
    }

    template<typename Callable>
    void handle_pipeline_request(Callable&& callable, traits::PipelineSupportTag<false>)
    {
        callable(adapter_);
    }

    UserStorageAdapter adapter_;
};

} // namespace storage
} // namespace optional
} // namespace splitio

#endif
