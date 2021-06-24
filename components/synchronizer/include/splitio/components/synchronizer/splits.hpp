#ifndef SPLITIO_COMPONENTS_SPLIT_SYNCHRONIZER_HPP
#define SPLITIO_COMPONENTS_SPLIT_SYNCHRONIZER_HPP

#include <functional>
#include <memory>

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/components/api/dtos/split_changes.hpp>
#include <splitio/components/api/common.hpp>
#include <splitio/components/api/splits.hpp>
#include <splitio/components/storage/split.hpp>
#include <splitio/components/models/split.hpp>
#include <splitio/components/runtime/runtime.hpp>

namespace splitio {
namespace components {
namespace synchronizer {

namespace detail {
    inline void no_op() {}
} // namespace detail

template<typename Fetcher = api::SplitFetcher<>, typename Storage = storage::SplitStorage>
class SplitSynchronizer
{
    using SplitChangesDTO = api::dtos::SplitChangesDTO;
    using ApiError = api::detail::ApiError;
    using FetcherCbArg = foundation::coreutil::Expected<SplitChangesDTO, ApiError>;
    using Logger = foundation::logging::Logger;

    public:

    using pointer_t = std::shared_ptr<SplitSynchronizer>;
    using storage_ptr_t = std::shared_ptr<Storage>;

    SplitSynchronizer(storage_ptr_t storage, Fetcher&& fetcher, Logger logger) :
        fetcher_{std::move(fetcher)},
        storage_{std::move(storage)},
        logger_{std::move(logger)}
    {}

    static pointer_t build(const runtime::Runtime<>& runtime, storage_ptr_t storage);

    template<typename Callable = decltype(detail::no_op)>
    void run(int64_t target_change_number = -1, Callable after = detail::no_op);

    template<typename Callable>
    void handle(FetcherCbArg&& changes_e, Callable after);

    private:
    Fetcher fetcher_;
    storage_ptr_t storage_;
    Logger logger_;
};

template<typename Fetcher, typename Storage>
template<typename Callable>
void SplitSynchronizer<Fetcher, Storage>::run(int64_t target_change_number, Callable after)
{
    auto cn{storage_->change_number()};
    fetcher_.fetch(std::bind(&SplitSynchronizer::handle<Callable>, this, std::placeholders::_1, std::move(after)), cn, target_change_number);
    SPLITIO_LOG_INFO(logger_, "Scheduled split fetch. Starting point: {}, target: {}", cn, target_change_number);
}

template<typename Fetcher, typename Storage>
template<typename Callable>
void SplitSynchronizer<Fetcher, Storage>::handle(FetcherCbArg&& changes_e, Callable after)
{
    if (!changes_e.has_result()) {
        SPLITIO_LOG_ERROR(logger_, "Split synchronization failed.");
        after();
        return;
    }

    auto& split_changes{changes_e.result()};
    if (split_changes.till() <= storage_->change_number()) {
        SPLITIO_LOG_INFO(logger_, "Split synchronization succeeded with no changes");
        after();
        return;
    }

    SPLITIO_LOG_INFO(logger_, "Split synchronization succeeded. New change number: {}", split_changes.till());

    // reorder the received splits list. Active first, Archived afterwards.
    auto& splits{split_changes.splits()};
    using models::Split;
    auto rbegin{std::partition(splits.begin(), splits.end(),
        [](const Split& s) { return s.status() == Split::Status::Active; }
    )};

    storage_->update(splits.begin(), rbegin, rbegin, splits.end(), split_changes.till());
}

} // namespace synchronizer
} // namespace components
} // namespace splitio

#endif
