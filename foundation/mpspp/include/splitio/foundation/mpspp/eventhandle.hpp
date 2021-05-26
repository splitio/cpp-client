#ifndef MPSPP_EVENT_HANDLE
#define MPSPP_EVENT_HANDLE

#include <memory>
#include <functional>
#include <splitio/foundation/mpspp/event.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {

template<typename EventType>
class EventHandle {

    public:
    EventHandle(std::shared_ptr<EventType>);
    EventHandle(const EventHandle<EventType>&) = default;
    EventHandle(EventHandle<EventType>&&) = default;
    EventHandle& operator=(const EventHandle<EventType>&) = default;
    EventHandle& operator=(EventHandle<EventType>&&) = default;

    void exec_if_valid(std::function<void(std::shared_ptr<EventType>)> func);
    bool is_active() const;
    bool cancel();

    private:
    std::weak_ptr<EventType> event_;
};

} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif // MPSPP_EVENT_HANDLE
