#include "splitio/foundation/coreutil/expected.hpp"
#include <iostream>
#include <splitio/foundation/http/response.hpp>

#include <regex>

namespace splitio {
namespace foundation {
namespace http {


// Response Status Line

ResponseStatusLine::ResponseStatusLine(std::string protocol, int64_t status, std::string reason) :
    protocol_{std::move(protocol)},
    status_{status},
    reason_{std::move(reason)}
{}

ResponseStatusLine::FactoryReturnType ResponseStatusLine::from_string(const std::string& status_line)
{
    // Parse according to https://www.w3.org/Protocols/rfc2616/rfc2616-sec6.html
    // Status-Line = HTTP-Version SP Status-Code SP Reason-Phrase CRLF
    static const std::regex StatusLineRegex{R"(^(.*) (.*) (.*)\r\n$)"};

    std::smatch matches;
    if (!std::regex_search(status_line, matches, StatusLineRegex) || matches.size() != 4) {
        return ResponseStatusLine::FactoryReturnErrorType{ResponseStatusLine::ConstructionError::BadStatusLine};
    }

    auto protocol{static_cast<std::string>(matches[1])};
    auto code_str{static_cast<std::string>(matches[2])};
    auto reason{static_cast<std::string>(matches[3])};
    try {
        auto int_code{std::stoi(code_str)};
        return ResponseStatusLine{std::move(protocol), int_code, std::move(reason)};
    } catch (...) {
        return ResponseStatusLine::FactoryReturnErrorType{ResponseStatusLine::ConstructionError::BadStatusCode};
    }
}

const std::string& ResponseStatusLine::protocol() const
{
    return protocol_;
}

const std::string& ResponseStatusLine::reason() const
{
    return reason_;
}

int64_t ResponseStatusLine::status() const
{
    return status_;
}


Response::Response(Request::Id request_id, ResponseStatusLine status_line, std::string body, Headers headers) :
    request_id_{request_id},
    status_line_{std::move(status_line)},
    body_{std::move(body)},
    headers_{std::move(headers)}
{}

Request::Id Response::request_id() const
{
    return request_id_;
}


const ResponseStatusLine& Response::status_line() const
{
    return status_line_;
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
