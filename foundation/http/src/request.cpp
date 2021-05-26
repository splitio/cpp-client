#include <chrono>
#include <splitio/foundation/http/request.hpp>

namespace splitio {
namespace foundation {
namespace http {


Request::Request(Verb verb, std::string url, Headers headers, std::string body, std::chrono::seconds read_timeout) :
    verb_{verb},
    url_{std::move(url)},
    headers_{std::move(headers)},
    body_{std::move(body)},
    read_timeout_{read_timeout}
{}

Request::Verb Request::verb() const
{
    return verb_;
}

const std::string& Request::url() const
{
    return url_;
}

const Headers& Request::headers() const
{
    return headers_;
}

const std::string& Request::body() const
{
    return body_;
}

std::chrono::seconds Request::read_timeout() const
{
    return read_timeout_;
}

} // namespace http
} // namespace foundation
} // namespace splitio
