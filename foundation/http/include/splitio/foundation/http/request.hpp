#ifndef SPLITIO_FOUNDATION_HTTP_REQUEST_HPP
#define SPLITIO_FOUNDATION_HTTP_REQUEST_HPP

#include <string>
#include <chrono>

#include <splitio/foundation/http/headers.hpp>

namespace splitio {
namespace foundation {
namespace http {

/// \brief  HTTP Request data class
class Request
{
    public:

    using Id = uint64_t;

    /// \brief  Request Verb types
    enum class Verb
    {
        Get,
        Post,
        Put,
        Patch,
        Delete
    };

    /// \brief Helper class to more easily build request objects.
    class Builder
    {
        public:
        /// \name Methods used to set different properties of the request being built
        /// \{
        Builder& with_verb(Request::Verb verb) { verb_ = verb; return *this; }
        Builder& with_url(std::string url) { url_ = std::move(url); return *this; }
        Builder& with_headers(Headers headers) { headers_ = std::move(headers); return *this; }
        Builder& with_body(std::string body) { body_ = std::move(body); return *this; }
        Builder& with_read_timeout(std::chrono::seconds how_long) { read_timeout_ = how_long; return *this; }
        Builder& is_streaming(bool streaming) { event_stream_ = streaming; return *this; }
        /// \}
        
        /// \brief Build the request with the configured properties
        ///
        /// \return A Request object built with the configured properties
        Request build() { return Request{verb_, std::move(url_), std::move(headers_), std::move(body_), read_timeout_}; }

        private:
        Request::Verb verb_{Verb::Get};
        std::string url_;
        Headers headers_;
        std::string body_;
        std::chrono::seconds read_timeout_{10};
        bool event_stream_{false};
    };

    /// \brief Main constructor
    ///
    /// \param verb         HTTP Verb to use
    /// \param url          URL where request is made to (should include qs)
    /// \param headers      Headers to be sent with the request
    /// \param body         string encoded request body
    /// \param read_timeout How long to keep this request alive since the last time we recevied data from the server
    Request(Verb verb, std::string url, Headers headers, std::string body, std::chrono::seconds read_timeout);

    /// \name Request special functions
    /// \{
    ~Request() = default;
    Request(const Request&) = default;
    Request& operator=(const Request&) = default;
    Request(Request&&) = default;
    Request& operator=(Request&&) = default;
    /// \}

    /// \brief Access the HTTP Verb
    ///
    /// \return Verb used
    Verb verb() const;

    /// \brief Access the URL
    ///
    /// \return const reference to the url string
    const std::string& url() const;

    /// \brief Access the headers
    ///
    /// \return const reference to the headers object
    const Headers& headers() const;

    /// \brief Access the body
    ///
    /// \return const reference to the request body
    const std::string& body() const;

    /// \brief Access the read timeout
    ///
    /// \return read timeout as chrono::seconds
    std::chrono::seconds read_timeout() const;

    private:
    Verb verb_{Verb::Get};
    std::string url_;
    Headers headers_;
    std::string body_;
    std::chrono::seconds read_timeout_{10};
};

} // namespace http
} // namespace foundation
} // namespace splitio

#endif
