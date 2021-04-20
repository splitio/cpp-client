#ifndef SPLITIO_FOUNDATION_SSE_HPP
#define SPLITIO_FOUNDATION_SSE_HPP

#include <ostream>
#include <string>
#include <vector>
#include <splitio/foundation/coreutil/expected.hpp>

namespace splitio {
namespace foundation {
namespace sse {

class Event
{
    public:
    Event(std::string id, std::string event, std::string data, int retry);
    Event() = delete;
    ~Event() = default;
    Event(const Event&) = default;
    Event(Event&&) noexcept = default;
    Event& operator=(const Event&) = delete;
    Event& operator=(Event&&) noexcept = delete; // deleted to make POD immutable

    const std::string& id() const noexcept;
    const std::string& event() const noexcept;
    const std::string& data() const noexcept;
    int retry() const noexcept;

    class Builder
    {
        public:
        Builder() = default;
        ~Builder() = default;
        Builder(const Builder&) = delete;
        Builder& operator=(const Builder&) = delete;
        Builder(Builder&&) noexcept = default;
        Builder& operator=(Builder&&) noexcept = default;

        Builder& with_id(std::string id) { id_ = std::move(id); return *this; }
        Builder& with_event(std::string event) { event_ = std::move(event); return *this; }
        Builder& with_data(std::string data) { data_ = std::move(data); return *this; }
        Builder& with_retries(int retry) { retry_ = retry; return *this; }
        bool is_empty() const { return id_.empty() && event_.empty() && data_.empty(); }

        private:
        std::string id_;
        std::string event_;
        std::string data_;
        int retry_{0};

        public:
        Event build() { return Event{std::move(id_), std::move(event_), std::move(data_), retry_}; }
    };

    private:
    const std::string id_;
    const std::string event_;
    const std::string data_;
    const int retry_{0};
};

} // namespace sse
} // namespace foundation
} // namespace splitio

namespace std {

std::ostream& operator<<(std::ostream& os, const splitio::foundation::sse::Event& event);

} // namespace std

#endif

