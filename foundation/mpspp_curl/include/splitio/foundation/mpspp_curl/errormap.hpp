#ifndef SPLITIO_FOUNDATION_MPSPP_CURL_ERRORMAP_HPP
#define SPLITIO_FOUNDATION_MPSPP_CURL_ERRORMAP_HPP

#include <splitio/foundation/http/callback.hpp>

#ifdef _WIN32
    #define NOMINMAX
#endif

#include <curl/curl.h>

#ifdef _WIN32
    #undef NOMINMAX
#endif

namespace splitio {
namespace foundation {
namespace mpspp_curl {

http::Error map_curl_status(CURLcode code);

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

#endif
