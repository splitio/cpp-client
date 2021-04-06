#include <curl/curl.h>

namespace splitio {
namespace foundation {
namespace mpspp_curl {


class CurlGlobalState
{
    public:
    CurlGlobalState() { curl_global_init(CURL_GLOBAL_ALL); }
    ~CurlGlobalState() { curl_global_cleanup(); }
};

static CurlGlobalState state_manager;

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

