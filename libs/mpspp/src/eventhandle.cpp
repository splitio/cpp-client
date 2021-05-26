#include <splitio/foundation/mpspp/eventhandle.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {

template<typename EventType>
EventHandle<EventType>::EventHandle(std::shared_ptr<EventType> e) : event_{e} {}

// template<typename EventType>
// bool EventHandle<EventType>::is_active() const {
//     auto as_shared = event_.lock();
//     return as_shared && as_shared->is_active();
// }
// 
// template<typename EventType>
// bool EventHandle<EventType>::cancel() {
//     auto as_shared = event_.lock();
//     if (!as_shared) {
//         return false;
//     }
// 
//     as_shared->cancel();
//     return true;
// }

template<typename EventType>
void EventHandle<EventType>::exec_if_valid(std::function<void(std::shared_ptr<EventType>)> func)
{
    auto locked = event_.lock();
    if (locked) {
        func(locked);
    }
}


template class EventHandle<FileDescriptorEvent>;
template class EventHandle<TimerEvent>;

} // namespace mpspp
} // namespace foundation
} // namespace splitio
