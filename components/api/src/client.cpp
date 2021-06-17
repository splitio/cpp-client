#include <splitio/components/api/client.hpp>

namespace splitio {
namespace components {
namespace api {

SplitApiUrls SplitApiUrls::default_values()
{
    return SplitApiUrls{
        .sdk        = "https://sdk.split.io",
        .events     = "https://events.split.io",
        .auth       = "https://auth.split.io",
        .streaming  = "https://streaming.split.io",
    };
}

namespace detail {

Headers build_global_headers(const std::string& apikey, void* metadata)
{
    // TODO(mredolatti): Add proper metadata
    (void)metadata;
    return Headers{{"Authorization", "Bearer " + apikey}};
}

}; // namespace detail



} // namespace api
} // namespace components
} // namespace splitio
