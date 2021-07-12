#ifndef SPLITIO_COMPONENTS_API_IN_FLIGHT_REQ_TRACKER_HPP
#define SPLITIO_COMPONENTS_API_IN_FLIGHT_REQ_TRACKER_HPP

#include <condition_variable>
#include <unordered_set>
#include <mutex>
#include <condition_variable>

#include <splitio/foundation/http/request.hpp>
#include <splitio/components/api/client.hpp>

namespace splitio {
namespace components {
namespace api {
namespace internal {

template<
    template<typename...> class Set = std::unordered_set,
    typename HttpClient = DefaultHttpClient
>
class InFlightRequestTracker
{

    public:
    using set_t = Set<foundation::http::Request::Id>;

    InFlightRequestTracker(InFlightRequestTracker&& other) noexcept
    {
        std::lock_guard<std::mutex> lk{other.mtx_};
        in_flight_ = std::move(other.in_flight_);
    }

    InFlightRequestTracker() = default;
    ~InFlightRequestTracker() = default;
    InFlightRequestTracker(const InFlightRequestTracker&) = delete;
    InFlightRequestTracker& operator=(const InFlightRequestTracker&) = delete;
    InFlightRequestTracker& operator=(InFlightRequestTracker&&) noexcept = default;

    void track(foundation::http::Request::Id id)
    {
        std::lock_guard<std::mutex> lk{mtx_};
        in_flight_.insert(id);
    }

    void untrack(foundation::http::Request::Id id)
    {
        bool ready{};
        {
            std::lock_guard<std::mutex> lk{mtx_};
            in_flight_.erase(id);
            ready = in_flight_.empty();
        }

        if (ready) {
            done_.notify_all();
        }
    }

    void wait()
    {
        std::unique_lock<std::mutex> lk{mtx_};
        if (in_flight_.empty()) {
            return;
        }
        done_.wait(lk, [this]() { return in_flight_.empty(); });
    }

    private:
    set_t in_flight_;
    std::mutex mtx_;
    std::condition_variable done_;
};

} // namespace internal
} // namespace api
} // namespace components
} // namespace splitio

#endif
