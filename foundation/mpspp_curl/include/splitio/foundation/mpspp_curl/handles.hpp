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

/// \brief  Memory-safe curl easy handle wrapper.
class EasyHandle
{
    public:
    /// \brief  Allocates nd initializes a curl easy handle
    EasyHandle();

    /// \name   Special functions
    /// \{
    ~EasyHandle() = default;
    EasyHandle(const EasyHandle&) = delete;
    EasyHandle& operator=(const EasyHandle&) = delete;
    EasyHandle(EasyHandle&&) = default;
    EasyHandle& operator=(EasyHandle&&) = default;
    /// \}

    /// \brief  Access the raw curl handle
    ///
    /// \return raw curl handle
    CURL* raw() const;

    /// \brief  Fetch the response status code
    ///
    /// \return status code of finished request
    int64_t fetch_response_status_code() const;

    /// \brief  Fetch private data associated to handle
    ///
    /// \return pointer to private data associated to the handle
    void* fetch_private_data() const;

    /// \brief  Fetch private data pointer from curl handle
    ///
    /// \param  raw  raw curl handle
    ///
    /// \return type erased (void*) pointer to private data
    static void* private_data_from_raw(CURL* raw);

    /// \brief  Set option to value
    ///
    /// \tparam OptionType  Option type
    /// \tparam ValueType   Value type
    /// \param option   Option name
    /// \param value    Option value
    ///
    /// \return         Internal curl code indicating success or error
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

/// \brief  Curl Mult-Handle memory-safe wrapper
class MultiHandle
{

    public:
    /// \brief  Allocate and initialize a curl multi-handle 
    MultiHandle();

    /// \name   Special functions
    /// \{
    ~MultiHandle() = default;
    MultiHandle(const MultiHandle&) = delete;
    MultiHandle& operator=(const EasyHandle&) = delete;
    MultiHandle(MultiHandle&&) = default;
    MultiHandle& operator=(MultiHandle&&) = default;
    /// \}

    /// \brief Add an easy handle to this multi-handle
    ///
    /// \param EasyHandle easy handle to add
    ///
    /// \return whther the linking was successful
    CURLMcode add_easy_handle(const EasyHandle&);

    /// \brief 
    ///
    /// \param EasyHandle
    ///
    /// \return 
    CURLMcode remove_easy_handle(const EasyHandle&);

    /// \brief  Get an incoming message for the associated handles (if any)
    ///
    /// \return message or nullptr
    CURLMsg* info_read();

    /// \brief Assign private data to an fd/socket linked to this handle
    ///
    /// \param socket   S
    /// \param data     type erase pointer to data (void*)
    ///
    /// \return operation status code
    CURLMcode assign(curl_socket_t socket, void* data);

    /// \brief  Notify curl that something was updated in a particular socket/fd
    ///
    /// \param socket   which socket/fd was impacted
    /// \param action   what happened
    ///
    /// \return 
    CURLMcode socket_action(curl_socket_t socket, int action);

    /// \brief  Set option to value
    ///
    /// \tparam OptionType  Option type
    /// \tparam ValueType   Value type
    /// \param option       Option name
    /// \param value        Option value
    ///
    /// \return         Internal curl code indicating success or error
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
