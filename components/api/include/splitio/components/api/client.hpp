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

struct SplitApiUrls
{
    std::string sdk;
    std::string events;
    std::string auth;
    std::string streaming;

    static SplitApiUrls default_values();
};

namespace detail {

Headers build_global_headers(const std::string& apikey, void* metadata);

}; // namespace detail

namespace urlpaths {
const std::string SplitChanges{"/api/splitChanges"};
}; // namespace urlpaths

template<class HttpClient = DefaultHttpClient>
class SplitApiClient
{
    public:
    using pointer_t = std::shared_ptr<SplitApiClient>;
    using callback_t = foundation::http::Callback;
    using callback_arg_t = foundation::http::CallbackArg;
    
    explicit SplitApiClient(
            HttpClient http_client, 
            std::string apikey, 
            SplitApiUrls urls = SplitApiUrls::default_values()) :
        apikey_{std::move(apikey)},
        global_headers_{detail::build_global_headers(apikey_, nullptr)},
        urls_{std::move(urls)},
        client_{std::move(http_client)}
    {}

    SplitApiClient() = delete;
    SplitApiClient(const SplitApiClient&) = delete;
    SplitApiClient(SplitApiClient&&) noexcept = default;
    SplitApiClient& operator=(const SplitApiClient&) = delete;
    SplitApiClient& operator=(SplitApiClient&&) = delete;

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
