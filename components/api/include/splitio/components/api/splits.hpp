#ifndef SPLITIO_COMPONENTS_API_SPLIT_FETCHER_HPP
#define SPLITIO_COMPONENTS_API_SPLIT_FETCHER_HPP

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/coreutil/scopeguard.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/serialization/json.hpp>
#include <splitio/foundation/serialization/common.hpp>
#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/response.hpp>
#include <splitio/components/api/client.hpp>
#include <splitio/components/api/reqtracker.hpp>
#include <splitio/components/api/dtos/split_changes.hpp>
#include <splitio/components/api/common.hpp>

#include <string>
#include <utility>
#include <atomic>

namespace splitio {
namespace components {
namespace api {

namespace detail {

template<typename Fetcher, typename Callable>
class SplitFetchContext
{
    using internal_cb_arg_t = typename Fetcher::apiclient_cb_t;

    public:
    using callable_arg_t = foundation::coreutil::Expected<dtos::SplitChangesDTO, detail::ApiError>;
    using unsuccessful_arg_t = foundation::coreutil::Unexpected<detail::ApiError>;

    explicit SplitFetchContext(Fetcher& fetcher, Callable callable, int64_t cn, int64_t target_cn = -1) :
        fetcher_{fetcher},
        callback_{std::move(callable)},
        cn_{cn},
        target_cn_{target_cn}
    {}

    SplitFetchContext() = delete;
    ~SplitFetchContext() = default;
    SplitFetchContext(const SplitFetchContext&) = default; // figure out whenthis is called and delete it :)
    SplitFetchContext(SplitFetchContext&&) noexcept = default;
    SplitFetchContext& operator=(const SplitFetchContext&) = delete;
    SplitFetchContext& operator=(SplitFetchContext&&) noexcept = default;

    void operator()(internal_cb_arg_t&& response_e)
    {
        ++attempts_;
        if (!response_e.has_result()) {
            auto& error{response_e.error()};
            fetcher_.handle(error.id(), std::move(*this), unsuccessful_arg_t{ApiError{ApiError::Type::Transport, error.error()}});
            return;
        }

        auto& response{response_e.result()};
        auto status_code{response.status_line().status()};
        if (status_code != 200) {
            fetcher_.handle(response.request_id(), std::move(*this), unsuccessful_arg_t{ApiError{ApiError::Type::HttpStatus, status_code}});
            return;
        }

        using JSONSerializer = foundation::serialization::json::Serializer;
        using SCMapper = dtos::SplitChangesMapper<JSONSerializer, foundation::serialization::policies::Value>;
        auto split_changes_e{JSONSerializer::template deserialize<SCMapper>(response.body())};
        if (!split_changes_e.has_result()) {
            fetcher_.handle(response.request_id(), std::move(*this), unsuccessful_arg_t{ApiError{ApiError::Type::Parsing, split_changes_e.error()}});
            return;
        }

        fetcher_.handle(response.request_id(), std::move(*this), callable_arg_t{std::move(split_changes_e.result())});
    }

    int attempts() { return attempts_; }
    int64_t cn() { return cn_; }
    int64_t target_cn() { return target_cn_; }
    Callable& callback() { return callback_; }

    private:
    Fetcher& fetcher_;
    Callable callback_;
    int attempts_{};
    int64_t cn_;
    int64_t target_cn_;
};

} // namespace detail

template<typename Client = SplitApiClient<>, template<typename...> class Context = detail::SplitFetchContext>
class SplitFetcher
{
    template<typename Callable>
    using context_t = Context<SplitFetcher, Callable>;

    public:
    using apiclient_cb_t = typename Client::callback_arg_t;
    using callback_t = foundation::coreutil::Expected<api::dtos::SplitChangesDTO, detail::ApiError>;

    SplitFetcher(std::shared_ptr<Client> client, foundation::logging::Logger logger) :
        client_{std::move(client)},
        logger_{std::move(logger)}
    {}

    ~SplitFetcher() // NOLINT
    {
        active_.store(false);
        request_tracker_.wait();
    }

    SplitFetcher(SplitFetcher&& other) noexcept :
        client_{std::move(other.client_)},
        logger_{std::move(other.logger_)},
        max_attempts_{other.max_attempts_},
        active_{other.active_.load()}
    {}

    SplitFetcher() = delete;
    SplitFetcher(const SplitFetcher&) = delete;
    SplitFetcher& operator=(const SplitFetcher&) = delete;
    SplitFetcher& operator=(SplitFetcher&&) = delete;
   
    template<typename Callable>
    void fetch(Callable callable, int64_t cn, int64_t target_cn = -1)
    {
        if (!active_.load()) {
            // TODO(mredolatti): log more detailed output.
            SPLITIO_LOG_WARN(logger_, "SplitFetcher is being destroyed. Dropping request");
            return;
        }

        context_t<Callable> ctx{*this, std::move(callable), cn, target_cn};
        request_tracker_.track(client_->split_changes(std::move(ctx), cn));
    }

    // TODO(mredolatti): see if we can make this private and friend all instantiations of context
    template<typename Callable>
    void handle(foundation::http::Request::Id request_id, context_t<Callable>&& ctx, typename context_t<Callable>::callable_arg_t result)
    {
        // Ensure that the current request is untracked (marked as completed) AFTER the function ends.
        using foundation::coreutil::on_scope_exit;
        auto cleanup{on_scope_exit([this, request_id]() { request_tracker_.untrack(request_id); })};

        if (!active_.load()) {
            // TODO(mredolatti): log more detailed output.
            SPLITIO_LOG_WARN(logger_, "SplitFetcher is being destroyed. Dropping received response");
            return;
        }

        if (!result.has_result()) {
            auto& error{result.error()};
            switch (error.type) {
                case detail::ApiError::Type::Transport:
                    SPLITIO_LOG_DEBUG(logger_, "Transport error when issuing splitChanges request. Error code: {}",
                            static_cast<foundation::http::Error>(error.code));
                    break;
                case detail::ApiError::Type::HttpStatus:
                    SPLITIO_LOG_DEBUG(logger_, "Http error error when issuing splitChanges request. Status code: {}", error.code);
                    break;
                case detail::ApiError::Type::Parsing:
                    SPLITIO_LOG_DEBUG(logger_, "Request body parse error on splitChanges response. Error code: {}", error.code);
                    break;
            }

            if (ctx.attempts() < max_attempts_) {
                request_tracker_.track(client_->split_changes(std::move(ctx), ctx.cn()));
            } else {
                // If we reach the max number of attempts, we invoke the callback with the last error
                ctx.callback()(std::move(result));
            }
            return;
        }

        // keep a copy of since & till prior to handing over splitChanges list.
        auto since{result.result().since()};
        auto till{result.result().till()};
        ctx.callback()(std::move(result));

        // if we have attempts left and we still haven't hit reached the target change number
        // (or since != till)
        if ((ctx.attempts() < max_attempts_) && (since < till || till < ctx.target_cn())) {
            request_tracker_.track(client_->split_changes(std::move(ctx), till));
        }
    }

    private:
    std::shared_ptr<Client> client_;
    foundation::logging::Logger logger_;
    int max_attempts_{10};
    std::atomic_bool active_{true};
    internal::InFlightRequestTracker<> request_tracker_;
};

} // namespace api
} // namespace components
} // namespace splitio

#endif
