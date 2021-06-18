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

/// \brief  Map a curl internal error to a "generic" transport error
///
/// \param code Internal curl error code
///
/// \return transport error
http::Error map_curl_status(CURLcode code);

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

#endif
