#ifndef MPSPP_DRIVERS_CURL_HANDLES
#define MPSPP_DRIVERS_CURL_HANDLES

#include <memory>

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



class EasyHandle
{
    public:
    EasyHandle();
    ~EasyHandle() = default;
    EasyHandle(const EasyHandle&) = delete;
    EasyHandle& operator=(const EasyHandle&) = delete;
    EasyHandle(EasyHandle&&) = default;
    EasyHandle& operator=(EasyHandle&&) = default;

    CURL* raw() const;
    int64_t fetch_response_status_code() const;
    void* fetch_private_data() const;

    static void* private_data_from_raw(CURL* raw);

    template<typename OptionType, typename ValueType>
    CURLcode setopt(OptionType&& option, ValueType&& value);



    private:
    std::unique_ptr<CURL, void(*)(CURL*)> handle_;
};

template<typename OptionType, typename ValueType>
CURLcode EasyHandle::setopt(OptionType&& option, ValueType&& value)
{
    return curl_easy_setopt(raw(), std::forward<OptionType>(option), std::forward<ValueType>(value));
}

class MultiHandle
{

    public:
    MultiHandle();
    ~MultiHandle() = default;
    MultiHandle(const MultiHandle&) = delete;
    MultiHandle& operator=(const EasyHandle&) = delete;
    MultiHandle(MultiHandle&&) = default;
    MultiHandle& operator=(MultiHandle&&) = default;

    CURLMcode add_easy_handle(const EasyHandle&);
    CURLMcode remove_easy_handle(const EasyHandle&);
    CURLMsg* info_read();
    CURLMcode assign(curl_socket_t socket, void* data);
    CURLMcode socket_action(curl_socket_t socket, int action);

    template<typename OptionType, typename ValueType>
    CURLMcode setopt(OptionType&& option, ValueType&& value);

    private:
    int still_running_{0};
    std::unique_ptr<CURLM, CURLMcode(*)(CURLM*)> handle_;

};

template<typename OptionType, typename ValueType>
CURLMcode MultiHandle::setopt(OptionType&& option, ValueType&& value)
{
    return curl_multi_setopt(handle_.get(), std::forward<OptionType>(option), std::forward<ValueType>(value));
}

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

#endif
