#ifndef MPSPP_HTTP_COMMONS_RESPONSE
#define MPSPP_HTTP_COMMONS_RESPONSE

#include <splitio/foundation/http/headers.hpp>
#include <splitio/foundation/coreutil/expected.hpp>
#include <string>

namespace splitio {
namespace foundation {
namespace http {

class ResponseStatusLine
{
    public:
    ResponseStatusLine(std::string protocol, int64_t status, std::string reason);
    ResponseStatusLine() = delete;
    ~ResponseStatusLine() = default;
    ResponseStatusLine(const ResponseStatusLine&) = default;
    ResponseStatusLine(ResponseStatusLine&&) noexcept = default;
    ResponseStatusLine& operator=(const ResponseStatusLine&) = delete;
    ResponseStatusLine& operator=(ResponseStatusLine&&) noexcept = delete;

    enum class ConstructionError
    {
        BadStatusLine,
        BadStatusCode
    };
    using FactoryReturnType = coreutil::Expected<ResponseStatusLine, ConstructionError>;
    using FactoryReturnErrorType = coreutil::Unexpected<ConstructionError>;

    static FactoryReturnType from_string(const std::string& status_line);

    const std::string& protocol() const;
    int64_t status() const;
    const std::string& reason() const;

    private:
    const std::string protocol_;
    const int64_t status_;
    const std::string reason_;
};

class Response
{

    public:
    Response(ResponseStatusLine status_line, std::string body, Headers headers);
    Response(const Response&) = default;
    Response(Response&&) noexcept = default;
    Response& operator=(const Response&) = delete;
    Response& operator=(Response&&) noexcept = delete;
    const ResponseStatusLine& status_line() const;
    const std::string& body() const;
    const Headers& headers() const;

    private:
    const ResponseStatusLine status_line_;
    const std::string body_;
    const Headers headers_;
};

} // namespace http
} // namespace foundation
} // namespace splitio



#endif
