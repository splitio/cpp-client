#include <splitio/foundation/http/response.hpp>

namespace splitio {
namespace foundation {
namespace http {

Response::Response(int status_code, std::string body, Headers headers) :
    status_code_{status_code},
    body_{std::move(body)},
    headers_{std::move(headers)}
{}

int Response::status_code() const
{
    return status_code_;
}

const std::string& Response::body() const
{
    return body_;
}

const Headers& Response::headers() const
{
    return headers_;
}

} // namespace http
} // namespace foundation
} // namespace splitio
