#include <splitio/foundation/mpspp_curl/handles.hpp>
#include <cassert>

namespace splitio {
namespace foundation {
namespace mpspp_curl {

// EasyHandle method implementations

EasyHandle::EasyHandle() : handle_{curl_easy_init(), &curl_easy_cleanup} {}

CURL* EasyHandle::raw() const { return handle_.get(); }

int64_t EasyHandle::fetch_response_status_code() const
{
    long response_code{0}; // NOLINT(google-runtime-int) -- Honour libcurl internal types
    curl_easy_getinfo(raw(), CURLINFO_RESPONSE_CODE, &response_code);
    return static_cast<int64_t>(response_code);
}

void* EasyHandle::fetch_private_data() const
{
    return private_data_from_raw(raw());
}

void* EasyHandle::private_data_from_raw(CURL* raw)
{
    void* private_data;
    curl_easy_getinfo(raw, CURLINFO_PRIVATE, &private_data);
    return private_data;
}

// MultiHandle method implementations

MultiHandle::MultiHandle() : handle_{curl_multi_init(), &curl_multi_cleanup} 
{
    assert (handle_ != nullptr);
}

CURLMcode MultiHandle::socket_action(curl_socket_t socket, int action) 
{
    return curl_multi_socket_action(handle_.get(), socket, action, &still_running_);
}

CURLMcode MultiHandle::add_easy_handle(const EasyHandle& easy)
{
    return curl_multi_add_handle(handle_.get(), easy.raw());
}

CURLMcode MultiHandle::remove_easy_handle(const EasyHandle& easy)
{
    return curl_multi_remove_handle(handle_.get(), easy.raw());
}

CURLMsg* MultiHandle::info_read()
{
    int messages_left{0};
    return curl_multi_info_read(handle_.get(), &messages_left);
}


} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

