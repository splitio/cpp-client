#include "runtime/config.hpp"

#include <algorithm>

#include "runtime/flavor.hpp"
#include "split/version.hpp"

namespace split::runtime {

ServiceUrls ServiceUrls::FromSplitProxy(std::string_view base) {
    while (!base.empty() && base.back() == '/') base.remove_suffix(1);
    const std::string root(base);
    ServiceUrls urls;
    urls.sdk = root + "/api";
    urls.events = root + "/api";
    urls.auth = root + "/api";
    urls.telemetry = root + "/api";
    urls.streaming = root;
    return urls;
}

RuntimeConfig::RuntimeConfig(std::string key)
    : sdk_key(std::move(key)), sdk_version(std::string("cpp-") + split::Version()), flavor(MakeServerSideFlavor()) {}

Millis RuntimeConfig::SanitizeImpressionsRefreshRate(core::ImpressionsMode mode, std::optional<Millis> requested) {
    if (mode == core::ImpressionsMode::kDebug) {
        return requested ? std::max(*requested, Millis(1000)) : Millis(60'000);
    }
    return requested ? std::max(*requested, Millis(60'000)) : Millis(300'000);
}

std::string MaskKey(std::string_view key) {
    // Count UTF-8 code points, as Rust counts chars.
    std::vector<std::size_t> starts;
    for (std::size_t i = 0; i < key.size(); ++i) {
        if ((static_cast<unsigned char>(key[i]) & 0xC0) != 0x80) starts.push_back(i);
    }
    if (starts.size() <= 4) return "****";
    return "****" + std::string(key.substr(starts[starts.size() - 4]));
}

std::int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

}  // namespace split::runtime
