#ifndef SPLITIO_FOUNDATION_SSE_PARSER_HPP
#define SPLITIO_FOUNDATION_SSE_PARSER_HPP

#include <string>
#include <splitio/foundation/sse/sse.hpp>
#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/logging/logging.hpp>

namespace splitio {
namespace foundation {
namespace sse {

class Parser
{
    public:
    enum class Status
    {
        NotReady,
        Error
    };

    using Result = coreutil::Expected<std::vector<sse::Event>, Status>;
    using NoResult = coreutil::Unexpected<Status>;

    explicit Parser(logging::Logger logger);
    ~Parser() = default;
    Parser(const Parser&) = delete;
    Parser(Parser&&) noexcept = default;
    Parser& operator=(const Parser&) = delete;
    Parser& operator=(Parser&&) noexcept = default;

    Result push_data(const std::string& data);

    private:
    logging::Logger logger_;
    std::string buffer_;
};

} // namespace sse
} // namespace foundation
} // namespace splitio

#endif
