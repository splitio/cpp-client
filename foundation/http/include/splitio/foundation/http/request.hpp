#ifndef SPLITIO_FOUNDATION_HTTP_REQUEST_HPP
#define SPLITIO_FOUNDATION_HTTP_REQUEST_HPP

#include <string>
#include <chrono>

#include <splitio/foundation/http/headers.hpp>

namespace splitio {
namespace foundation {
namespace http {

class Request
{
    public:

    using Id = uint64_t;

    enum class Verb
    {
        Get,
        Post,
        Put,
        Patch,
        Delete
    };

    class Builder
    {
        public:
        Builder& with_verb(Request::Verb verb) { verb_ = verb; return *this; }
        Builder& with_url(std::string url) { url_ = std::move(url); return *this; }
        Builder& with_headers(Headers headers) { headers_ = std::move(headers); return *this; }
        Builder& with_body(std::string body) { body_ = std::move(body); return *this; }
        Builder& with_read_timeout(std::chrono::seconds how_long) { read_timeout_ = how_long; return *this; }
        Builder& is_streaming(bool streaming) { event_stream_ = streaming; return *this; }
        Request build() { return Request{verb_, std::move(url_), std::move(headers_), std::move(body_), read_timeout_}; }

        private:
        Request::Verb verb_{Verb::Get};
        std::string url_;
        Headers headers_;
        std::string body_;
        std::chrono::seconds read_timeout_{10};
        bool event_stream_{false};
    };

    Request(Verb verb, std::string url, Headers headers, std::string body, std::chrono::seconds read_timeout);
    Request(const Request&) = default;
    Request& operator=(const Request&) = default;
    Request(Request&&) = default;
    Request& operator=(Request&&) = default;
    Verb verb() const;
    const std::string& url() const;
    const Headers& headers() const;
    const std::string& body() const;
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
