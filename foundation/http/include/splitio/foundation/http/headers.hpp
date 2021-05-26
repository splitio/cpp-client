#ifndef MPSPP_HTTP_COMMONS_HEADERS
#define MPSPP_HTTP_COMMONS_HEADERS

#include <map>
#include <ostream>

namespace splitio {
namespace foundation {
namespace http {

using Headers = std::map<std::string, std::string>;
       
} // namespace http
} // namespace foundation
} // namespace splitio

namespace std {

std::ostream& operator<<(std::ostream& os, const splitio::foundation::http::Headers& headers);

} // namespace std

#endif
