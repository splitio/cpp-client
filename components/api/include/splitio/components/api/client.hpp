#ifndef SPLITIO_COMPONENTS_API_CLIENT_HPP
#define SPLITIO_COMPONENTS_API_CLIENT_HPP

#include <splitio/foundation/http/client.hpp>
#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/sse.hpp>
#include <splitio/foundation/http/callback.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>

#include <memory>

namespace splitio {
namespace components {
namespace api {

using foundation::http::Request;
using foundation::http::Headers;

using splitio::foundation::mpspp_curl::Session;
using DefaultHttpClient = splitio::foundation::http::BasicHttpClient<Session::Pointer>;

/// \brief   Struct describing split service URLs
struct SplitApiUrls
{
    std::string sdk;
    std::string events;
    std::string auth;
    std::string streaming;

    /// \brief  Construct a SplitApiUrls struct with default values
    ///
    /// \return Default URLs of the split public servers    
    static SplitApiUrls default_values();
};

namespace detail {

/// \brief   Setup Initial global headers that will go with all REST calls
///
/// \param   apikey     apikey associated to the org/env
/// \param   metadata   sdk & machine associated metadata that will be bundled in headers
///
/// \return  Headers container with apikey & metadata
Headers build_global_headers(const std::string& apikey, void* metadata);

}; // namespace detail

namespace urlpaths {
const std::string SplitChanges{"/api/splitChanges"};
}; // namespace urlpaths

/// \brief  ApiClient in charge of building and submitting requests to our BE's server endpoints
/// 
/// This class is agnostic to DTOs and domain-specific matters.
/// It's sole responsibility is to build the appropriate request for a known endpoint,
/// schedule it in the underlying http client implementation, and return a valid request id.
///
/// \tparam HttpClient http client interface & wrapper that accepts requests and callbacks
template<class HttpClient = DefaultHttpClient>
class SplitApiClient
{
    public:
    using pointer_t = std::shared_ptr<SplitApiClient>;
    using callback_t = foundation::http::Callback;
    using callback_arg_t = foundation::http::CallbackArg;
    
    /// \brief   Main constructor
    ///
    /// \param   http_client    http_client instance (will take ownership)
    /// \param   apikey         user-supplied api-key
    /// \param   urls           service urls
    explicit SplitApiClient(
            HttpClient http_client, 
            std::string apikey, 
            SplitApiUrls urls = SplitApiUrls::default_values()) :
        apikey_{std::move(apikey)},
        global_headers_{detail::build_global_headers(apikey_, nullptr)},
        urls_{std::move(urls)},
        client_{std::move(http_client)}
    {}

    /// @name Special member functions
    /// @{
    SplitApiClient() = delete;
    SplitApiClient(const SplitApiClient&) = delete;
    SplitApiClient(SplitApiClient&&) noexcept = default;
    SplitApiClient& operator=(const SplitApiClient&) = delete;
    SplitApiClient& operator=(SplitApiClient&&) = delete;
    /// @}

    /// \brief   Schedule a call to synchronize splits
    ///
    /// \param   callback       Function to invoke with a response or error
    /// \param   change_number  Change number used as a starting point (since qs param)
    /// \param   extra_headers  Extra headers used on top of the general ones
    foundation::http::Request::Id split_changes(callback_t callback, int64_t change_number = -1, const Headers& extra_headers = Headers{})
    {
        auto b{Request::Builder{}
            .with_verb(Request::Verb::Get)
            .with_url(urls_.sdk + urlpaths::SplitChanges + "?since=" + std::to_string(change_number))};

        if (!extra_headers.empty()) {
            // TODO(mredolatti): Add an `extend` method to the Headers template.
        } else {
            b.with_headers(global_headers_);
        }

        return client_.schedule(b.build(), std::move(callback));
    }

    private:
    std::string apikey_;
    Headers global_headers_;
    SplitApiUrls urls_;
    HttpClient client_;
};


} // namespace api
} // namespace components
} // namespace splitio

#endif
