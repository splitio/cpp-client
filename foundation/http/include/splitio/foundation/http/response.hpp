#ifndef MPSPP_HTTP_COMMONS_RESPONSE
#define MPSPP_HTTP_COMMONS_RESPONSE

#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/headers.hpp>
#include <splitio/foundation/coreutil/expected.hpp>
#include <string>

namespace splitio {
namespace foundation {
namespace http {

/// \brief Data class that represnts a standard HTTP response status line
class ResponseStatusLine
{
    public:
    /// \brief  Main constructor.
    ///
    /// \param  protocol    HTTP Protocol stirng (ie: HTTP/1.1)
    /// \param status       Integer status code representing the general outcome of the request
    /// \param reason       String version of the status code
    ResponseStatusLine(std::string protocol, int64_t status, std::string reason);

    /// \name Special functions
    /// \{
    ResponseStatusLine() = delete;
    ~ResponseStatusLine() = default;
    ResponseStatusLine(const ResponseStatusLine&) = default;
    ResponseStatusLine(ResponseStatusLine&&) noexcept = default;
    ResponseStatusLine& operator=(const ResponseStatusLine&) = delete;
    ResponseStatusLine& operator=(ResponseStatusLine&&) noexcept = default;
    /// \}

    /// \brief Why construction failed
    enum class ConstructionError
    {
        BadStatusLine,
        BadStatusCode
    };
    using FactoryReturnType = coreutil::Expected<ResponseStatusLine, ConstructionError>;
    using FactoryReturnErrorType = coreutil::Unexpected<ConstructionError>;

    /// \brief Static factory method for building a ResponseStatusLine object
    ///
    /// \param  string status line as received in the HTTP Response
    ///
    /// \return Parsed ResponseStatusLine if everything's ok. An empty result otherwise.
    static FactoryReturnType from_string(const std::string& status_line);

    /// \brief  Access the protocol
    ///
    /// \return const reference to the protocol string
    const std::string& protocol() const;

    /// \brief Access the status code
    ///
    /// \return integer response status code
    int64_t status() const;

    /// \brief  Access the reason string
    ///
    /// \return const reference to string containing the reason
    const std::string& reason() const;

    private:
    std::string protocol_;
    int64_t status_;
    std::string reason_;
};

class Response
{

    public:
    /// \brief  Main constructor
    ///
    /// \param status_line  ResponseStatusLine object
    /// \param body         String encoded body of the response
    /// \param headers      Response headers
    Response(Request::Id request_id, ResponseStatusLine status_line, std::string body, Headers headers);

    /// \name Special functions
    /// \{
    ~Response() = default;
    Response(const Response&) = default;
    Response(Response&&) noexcept = default;
    Response& operator=(const Response&) = delete;
    Response& operator=(Response&&) noexcept =default;
    /// \}
    
    /// \brief  Get the id of the request associated to this response
    ///
    /// \return Id of the request that triggered this response
    Request::Id request_id() const;

    /// \brief  Access the response status line
    ///
    /// \return const reference to the status line
    const ResponseStatusLine& status_line() const;

    /// \brief  Access the response body
    ///
    /// \return const reference to body
    const std::string& body() const;

    /// \brief  Access the response headers 
    ///
    /// \return const reference to response headers
    const Headers& headers() const;

    private:
    Request::Id request_id_;
    ResponseStatusLine status_line_;
    std::string body_;
    Headers headers_;
};

} // namespace http
} // namespace foundation
} // namespace splitio



#endif
