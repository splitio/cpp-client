#include <splitio/foundation/http/common.hpp>
#include <regex>

namespace splitio {
namespace foundation {
namespace http {

static const std::regex UrlRegex{R"~(^([a-zA-Z0-9]+):\/\/([^:\/]+)(\/[^?]+)?(\?.+){0,1}$)~"};

URL::URL(std::string protocol, std::string host, std::string path, query_t query) :
    protocol_{std::move(protocol)},
    host_{std::move(host)},
    path_{std::move(path)},
    query_{std::move(query)}
{}

static URL::ParseResult parse(const std::string& url_str)
{
    std::smatch capture;
    if (!std::regex_match(url_str, capture, UrlRegex) || capture.size() < 3) {
        return URL::InvalidResult{URL::ParseError::GeneralError};
    }

    auto path{static_cast<std::string>((capture.size() > 3) ? capture[3] : std::string{})};

    URL::query_t qs;
    if (capture.size() > 4) {
        auto parsed{URL::parse_query_string(capture[4])};
        if (!parsed.has_result()) {
            return URL::InvalidResult{parsed.error()};
        }
        qs = parsed.result();
    }

    return URL(capture[1], capture[2], std::move(path), std::move(qs));
}

const std::string& URL::protocol() const
{
    return protocol_;
}

const std::string& URL::host() const
{
    return host_;
}

const std::string& URL::path() const
{
    return path_;
}

const URL::query_t& URL::query() const
{
    return query_;
}

} // namespace http
} // namespace foundation
} // namespace splitio
