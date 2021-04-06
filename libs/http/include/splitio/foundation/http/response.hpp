#ifndef MPSPP_HTTP_COMMONS_RESPONSE
#define MPSPP_HTTP_COMMONS_RESPONSE

#include <string>
#include <splitio/foundation/http/headers.hpp>

namespace splitio {
namespace foundation {
namespace http {

class Response
{
    public:
    Response(int status_code, std::string body, Headers headers);
    int status_code() const;
    const std::string& body() const;
    const Headers& headers() const;

    private:
    int status_code_;
    std::string body_;
    Headers headers_;
};

} // namespace http
} // namespace foundation
} // namespace splitio



#endif
