#ifndef SPLITIO_FOUNDATION_SSE_HPP
#define SPLITIO_FOUNDATION_SSE_HPP

#include <ostream>
#include <string>
#include <vector>
#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/logging/logging.hpp>

namespace splitio {
namespace foundation {
namespace http {
namespace sse {

/// \brief SSE Event data class
class Event
{
    public:
    /// \brief  Constructor
    ///
    /// \param id       SSE Id
    /// \param event    Event type
    /// \param data     Event data
    /// \param retry    Event retry in
    Event(std::string id, std::string event, std::string data, int retry);

    /// \name Special functions
    /// \{
    Event() = delete;
    ~Event() = default;
    Event(const Event&) = default;
    Event(Event&&) noexcept = default;
    Event& operator=(const Event&) = delete;
    Event& operator=(Event&&) noexcept = delete; // deleted to make POD immutable
    /// \}

    /// \brief  Access the event id
    ///
    /// \return const ref to the event id 
    const std::string& id() const noexcept;

    /// \brief  Access the event type
    ///
    /// \return const ref to the event type
    const std::string& event() const noexcept;

    /// \brief  Access the event data
    ///
    /// \return const ref to the event data
    const std::string& data() const noexcept;

    /// \brief  Access the retry number
    ///
    /// \return the retry number int
    int retry() const noexcept;

    /// \brief Helper class for building events passing properties one by one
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

/// \brief SSE parser class
class Parser
{
    public:
    /// \brief  Possible non-ok status values when trying to build and event
    enum class Status
    {
        NotReady,
        Error
    };

    using Result = coreutil::Expected<std::vector<sse::Event>, Status>;
    using NoResult = coreutil::Unexpected<Status>;

    /// \brief Construct a parser
    ///
    /// \param logger   Logger instance to use during parsing
    explicit Parser(logging::Logger logger);

    /// \name Special functions
    /// \{
    Parser() = delete;
    ~Parser() = default;
    Parser(const Parser&) = delete;
    Parser(Parser&&) noexcept = default;
    Parser& operator=(const Parser&) = delete;
    Parser& operator=(Parser&&) noexcept = default;
    /// \}

    /// \brief Push some incoming data into the parser.
    ///
    /// If there's enough data, the parser will try to construct (and return) as many events as possible.
    /// If there's not enough data, an appropriate message will be returned.
    ///
    /// \param data string data read from the http transport
    ///
    /// \return A vector of events if there's enough data, a flag indicating the status otherwise.
    Result push_data(const std::string& data);

    private:
    logging::Logger logger_;
    std::string buffer_;
};

} // namespace sse
} // namespace http
} // namespace foundation
} // namespace splitio

namespace std {

/// \brief          SSEEvent ostream writer
///
/// \param os       output stream to write the event to
/// \param event    SSE event to write
///
/// \return         reference the target ostream. 
std::ostream& operator<<(std::ostream& os, const splitio::foundation::http::sse::Event& event);

} // namespace std

#endif

