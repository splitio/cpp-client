#include <splitio/foundation/sse/sse.hpp>

#include <splitio/foundation/coreutil/expected.hpp>

#include <splitio/foundation/backports/string_view.hpp>

#include <vector>

namespace splitio {
namespace foundation {
namespace sse {

Event::Event(std::string id, std::string event, std::string data, int retry) :
    id_{std::move(id)},
    event_{std::move(event)},
    data_{std::move(data)},
    retry_{retry}
{}

const std::string& Event::id() const noexcept
{
    return id_;
}
const std::string& Event::event() const noexcept
{
    return event_;
}

const std::string& Event::data() const noexcept
{
    return data_;
}

int Event::retry() const noexcept
{
    return retry_;
}

} // namespace sse
} // namespace foundation
} // namespace splitio

namespace std {

std::ostream& operator<<(std::ostream& os, const splitio::foundation::sse::Event& event)
{
    os << "{\n";
    os << '\t' << "id: " << event.id() << '\n';
    os << '\t' << "event: " << event.event() << '\n';
    os << '\t' << "data: " << event.data() << '\n';
    os << '\t' << "retry: " << event.retry() << '\n';
    return os << "}";
}

} // namespace std

