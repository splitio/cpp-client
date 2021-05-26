#ifndef SPLITIO_FOUNDATION_HTTP_COMMON_HPP
#define SPLITIO_FOUNDATION_HTTP_COMMON_HPP

#include <string>
#include <map>

#include <splitio/foundation/coreutil/expected.hpp>

namespace splitio {
namespace foundation {
namespace http {

class URL
{
    public:
    using query_t = std::map<std::string, std::string>;

    URL(std::string protocol, std::string host, std::string path, query_t query);

    enum class ParseError
    {
        GeneralError,
        QueryStringError
    };

    using ParseResult = coreutil::Expected<URL, ParseError>;
    using InvalidResult = coreutil::Unexpected<ParseError>;
    static ParseResult parse(const std::string& url_str);

    using ParseQsResult = coreutil::Expected<query_t, ParseError>;
    using InvalidQsResult = coreutil::Unexpected<ParseError>;
    static ParseQsResult parse_query_string(const std::string& query_string);

    const std::string& protocol() const;
    const std::string& host() const;
    const std::string& path() const;
    const query_t& query() const;

    private:
    std::string protocol_;
    std::string host_;
    std::string path_;
    query_t query_;
};

} // namespace http
} // namespace foundation
} // namespace splitio

#endif
