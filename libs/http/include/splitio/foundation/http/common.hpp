#ifndef SPLITIO_FOUNDATION_HTTP_COMMON_HPP
#define SPLITIO_FOUNDATION_HTTP_COMMON_HPP

#include <string>
#include <map>

namespace splitio {
namespace foundation {
namespace http {

class URL
{
    public:
    using query_t = std::map<std::string, std::string>;

    URL(std::string protocol, std::string host, std::string path, query_t query);
    static URL parse(const std::string& url_str);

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
