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

struct SplitApiUrls
{
    std::string sdk; // = "https://sdk.split.io/";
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

template<class HttpClient>
class BasicSplitApiClient
{
    public:
    using pointer_t = std::shared_ptr<BasicSplitApiClient>;
    using callback_t = foundation::http::Callback;
    using callback_arg_t = foundation::http::CallbackArg;
    
    explicit BasicSplitApiClient(
            HttpClient http_client, 
            std::string apikey, 
            SplitApiUrls urls = SplitApiUrls::default_values()) :
        apikey_{std::move(apikey)},
        global_headers_{detail::build_global_headers(apikey_, nullptr)},
        urls_{std::move(urls)},
        client_{std::move(http_client)}
    {}

    void split_changes(callback_t callback, int64_t change_number = -1, const Headers& extra_headers = Headers{})
    {
        auto b{Request::Builder{}
            .with_verb(Request::Verb::Get)
            .with_url(urls_.sdk + urlpaths::SplitChanges + "?since=" + std::to_string(change_number))};

        if (!extra_headers.empty()) {
            // TODO(mredolatti): Add an `extend` method to the Headers template.
        } else {
            b.with_headers(global_headers_);
        }

        client_.schedule(b.build(), std::move(callback));
    }

    private:
    const std::string apikey_;
    const Headers global_headers_;
    const SplitApiUrls urls_;
    HttpClient client_;
};

using splitio::foundation::mpspp_curl::Session;
using HttpClient = splitio::foundation::http::BasicHttpClient<Session::Pointer>;
using SplitApiClient = BasicSplitApiClient<HttpClient>;

} // namespace api
} // namespace components
} // namespace splitio

#endif
