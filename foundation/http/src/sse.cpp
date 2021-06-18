#include <splitio/foundation/http/sse.hpp>
#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/backports/string_view.hpp>

#include <string>
#include <vector>
#include <array>

namespace splitio {
namespace foundation {
namespace http {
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

// Parser

constexpr const char EventFieldSeparator{'\n'};
constexpr const char EventCommentPrefix{':'};
const std::string EventSeparator{"\n\n"};
const std::string FieldValueSeparator{": "};
const std::array<std::string, 4> ValidProperties{"id", "event", "data", "retry"};

// Private types
enum class ParseEventError {
    Empty,
    Comment,
    NewLineExpected
};

// Internal type aliases
using EventParseResult = coreutil::Expected<Event, ParseEventError>;
using RawEventsGatherResult = std::pair<std::vector<backports::string_view>, bool>;

// free functions forward declarations
std::vector<backports::string_view> get_raw_events(const std::string& data);
RawEventsGatherResult get_raw_events(logging::Logger& logger, const std::string& data, std::string& buffer);
EventParseResult parse_single_event(backports::string_view raw_event);

// Parser implementation

Parser::Parser(logging::Logger logger) :
    logger_{std::move(logger)}
{}

Parser::Result Parser::push_data(const std::string& data)
{
    const auto raw_events_res{get_raw_events(logger_, data, buffer_)};
    const auto& raw_events{raw_events_res.first};
    const auto should_clear_buffer{raw_events_res.second};
    if (should_clear_buffer) {
        buffer_.clear();
    }

    std::vector<Event> result;
    for (const auto& raw: raw_events) {
        auto parsed{parse_single_event(raw)};
        if (parsed.has_result()) {
            result.emplace_back(std::move(parsed.result()));
        } else {
            switch (parsed.error()) {
                case ParseEventError::Comment:
                    SPLITIO_LOG_DEBUG(logger_, "Parser: Received SSE comment: {}", raw);
                    break;
                case ParseEventError::Empty:
                    SPLITIO_LOG_WARN(logger_, "Parser: Received empty SSE event: {}", raw);
                    break;
                case ParseEventError::NewLineExpected:
                    SPLITIO_LOG_WARN(logger_, "Parser: Incomplete event received. Will try to join with next payload.");
                    buffer_ = raw.to_string();
                    break;
            }
        }
    }
    return result;
}

// Free funcitons implementation

/// \brief  Try to parse a single event from a string_view
///
/// \param raw_event string view with the payload received so far
///
/// \return A successful event or a parse error
EventParseResult parse_single_event(backports::string_view raw_event)
{
    Event::Builder event_builder;
    bool has_comment;
    while (true) {
        if (raw_event.size() == 1 && raw_event.front() == EventFieldSeparator) {
            // we reached the end of this event.
            break;
        }

        auto line_boundary{raw_event.find(EventFieldSeparator)};
        if (line_boundary == backports::string_view::npos) {
            // Since we're including all line breaks, if we reach the end of the data and not find one,
            // we have an error
            return coreutil::Unexpected<ParseEventError>{ParseEventError::NewLineExpected};
        }

        auto line{raw_event.substr(0, line_boundary)};
        raw_event = raw_event.substr(line_boundary + 1); // Advance to the next line (we can safely do this, since raw contais the ending "\n\n"
        if (!line.empty() && line.front() == EventCommentPrefix) { // This is a comment ignore this line.
            has_comment = true;
            continue;
        }

        auto name_end{line.find(FieldValueSeparator)};
        if ((name_end != backports::string_view::npos) && name_end < line.size()) { // ensure that name and value have a length greater than 0
            auto name{line.substr(0, name_end)};
            auto value{line.substr(name_end + FieldValueSeparator.size())};
            if (!name.empty() && !value.empty()) {
                switch (name.front()) {
                    case 'i': event_builder.with_id(value.to_string()); break;
                    case 'e': event_builder.with_event(value.to_string()); break;
                    case 'd': event_builder.with_data(value.to_string()); break;
                    case 'r': // TODO(mredolatti): Some day capture retries as well. Not used now
                    default: break;// ignore
                }
            }
        }
    }

    return !event_builder.is_empty() ? EventParseResult{event_builder.build()}
        : (has_comment ? coreutil::Unexpected<ParseEventError>{ParseEventError::Comment}
                       : coreutil::Unexpected<ParseEventError>{ParseEventError::Empty});
}

/// \brief Try to split raw data by Events separator
///
/// \param data data fetched from HTTP transport
///
/// \return sequence of string views pointing to events within the data
std::vector<backports::string_view> get_raw_events(const std::string& data)
{
    std::vector<backports::string_view> raw_events;
    backports::string_view data_view{data};
    while (true) {
        auto sep{data_view.find(EventSeparator)};
        if (sep == backports::string_view::npos) {
            break;
        }
        raw_events.emplace_back(data_view.substr(0, sep + EventSeparator.size())); // include event separator
        data_view = data_view.substr(sep + EventSeparator.size());
    }
    return raw_events;
}

/// \brief Try to split raw data by Events separator using a remaining buffer from previous parsing.
///
/// \param logger   Logger instance
/// \param data     Data fetched from HTTP transport
/// \param buffer   Data remaining from previous parsing.
///
/// \return sequence of string views pointing to events within the data
RawEventsGatherResult get_raw_events(logging::Logger& logger, const std::string& data, std::string& buffer)
{
    if (buffer.empty()) {
        return std::make_pair(get_raw_events(data), false);
    }
    // The following cases can be handled:
    // - The buffer ends in a non '\n' character:
    //      In this case we have an incomplete line. If the new data begins with a valid field name followed 
    //      by a semi-colon, we simply discard the old data, since the new data is probably a different set of events.
    //      If the data doesn't start with a valid field name, we append it to the old buffer and pray.
    // - The buffer ends in a '\n' (but "\n\n" wasn't found):
    //      In this case, we assume the buffer contains an incomplete set of complete event fields.
    //      The new data is appended as is to the buffer and again. WE PRAY for the best.
    backports::string_view data_view{data};
    auto first_field_value_sep{data_view.find(FieldValueSeparator)};
    if (first_field_value_sep != backports::string_view::npos) { // data has at least a field
        auto prefix{data_view.substr(0, first_field_value_sep)};
        if (buffer.back() != EventFieldSeparator && std::any_of(ValidProperties.cbegin(), ValidProperties.cend(),
                    [&prefix](const std::string& prop) { return prop == prefix; })) {

            // Previous data doesn't end with '\n' but new data starts with a valid property prefix. We did our best,
            // old data is discarded and new one is parsed.
            SPLITIO_LOG_WARN(logger, "Parser: Old data in buffer doesn't play well with new chunk. Discarding it.");
            SPLITIO_LOG_DEBUG(logger, "Discarded data: ", buffer);
            return std::make_pair(get_raw_events(data), true);
        }
    }
    return std::make_pair(get_raw_events(buffer + data), true);
}


} // namespace sse
} // namespace http
} // namespace foundation
} // namespace splitio

namespace std {

std::ostream& operator<<(std::ostream& os, const splitio::foundation::http::sse::Event& event)
{
    os << "{\n";
    os << '\t' << "id: " << event.id() << '\n';
    os << '\t' << "event: " << event.event() << '\n';
    os << '\t' << "data: " << event.data() << '\n';
    os << '\t' << "retry: " << event.retry() << '\n';
    return os << "}";
}

} // namespace std

