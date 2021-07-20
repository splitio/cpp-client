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

/// \brief  Utility that keeps track of in-flight requests and supports waiting
///
/// Allows the user to track requests as soon as they're scheduled and wait for them
/// (syncrhonize) to prevent resources required by these handlers to be be used after destroyed.
///
/// \tparam   Set   Class template that can be instantiated for a specific type and act as a set
template<template<typename...> class Set = std::unordered_set>
class InFlightRequestTracker
{

    public:
    using set_t = Set<foundation::http::Request::Id>;

    /// \brief Move constructor
    ///
    /// \param other    r-value ref to an expiring instance of a tracker
    InFlightRequestTracker(InFlightRequestTracker&& other) noexcept :
        mtx_{},
        done_{}
    {
        std::lock_guard<std::mutex> lk{other.mtx_};
        in_flight_ = std::move(other.in_flight_);
    }

    /// @name Special member functions
    /// @{
    InFlightRequestTracker() = default;
    ~InFlightRequestTracker() = default;
    InFlightRequestTracker(const InFlightRequestTracker&) = delete;
    InFlightRequestTracker& operator=(const InFlightRequestTracker&) = delete;
    InFlightRequestTracker& operator=(InFlightRequestTracker&&) noexcept = default;
    /// @}

    /// \brief   Track a request id
    ///
    /// \param   id id to track
    void track(foundation::http::Request::Id id)
    {
        std::lock_guard<std::mutex> lk{mtx_};
        in_flight_.insert(id);
    }

    /// \brief   Untrack a request id
    ///
    /// \param   id id to stop tracking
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

    /// \brief   Wait until no requests are currently in flight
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
