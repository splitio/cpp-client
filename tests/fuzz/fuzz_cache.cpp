// libFuzzer target: the client-side persistent cache file. A damaged, truncated, hostile or foreign file
// must never throw out of Load() or out of parsing the flags it holds, hang, or trip a sanitizer; the
// worst outcome must be "no cache".
//
// The first byte picks the mode: with bit 0 clear the rest is written to the file as it is (this
// exercises the early rejections); with bit 0 set the rest is read as JSON and its version, fingerprint and
// time are patched so it passes the validity checks and the stored definitions are parsed too.
#include <unistd.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "client_side/cache.hpp"
#include "core/json.hpp"
#include "runtime/config.hpp"
#include "runtime/logger.hpp"
#include "server_side/consumer.hpp"

namespace {

namespace fs = std::filesystem;
using split::core::Json;

constexpr std::int64_t kNow = 1700000000000;

struct Fixture {
    fs::path dir = fs::temp_directory_path() / ("split-fuzz-cache-" + std::to_string(::getpid()));
    split::runtime::DeviceCache cache;

    Fixture() : cache(MakeConfig(dir), {"sdk-key", "device", ""}, split::runtime::Logger()) {
        fs::create_directories(dir);
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    static split::runtime::CacheConfig MakeConfig(const fs::path& dir) {
        split::runtime::CacheConfig config;
        config.directory = dir.string();
        return config;
    }

    std::string Fingerprint() const {
        const std::string name = fs::path(cache.path()).filename().string();
        const std::string marker = "split-cache-";
        const auto start = name.find(marker) + marker.size();
        return name.substr(start, name.size() - start - std::string(".json").size());
    }
};

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const Fixture fixture;
    if (size == 0) return 0;
    std::string body(reinterpret_cast<const char*>(data) + 1, size - 1);
    if ((data[0] & 1) != 0) {
        Json doc = Json::parse(body, nullptr, false);
        if (!doc.is_object()) doc = Json::object();
        doc["v"] = 1;
        doc["fp"] = fixture.Fingerprint();
        doc["saved"] = kNow - 1000;
        body = doc.dump(-1, ' ', false, Json::error_handler_t::replace);
    }
    {
        std::ofstream out(fixture.cache.path(), std::ios::binary | std::ios::trunc);
        out << body;
    }
    split::runtime::DeviceCache cache(Fixture::MakeConfig(fixture.dir), {"sdk-key", "device", ""},
                                      split::runtime::Logger());
    const auto loaded = cache.Load(kNow);
    if (!loaded) return 0;
    const split::runtime::Logger logger;
    for (const auto& raw : loaded->flags) {
        split::runtime::ParseStoredFlag(raw.dump(-1, ' ', false, Json::error_handler_t::replace), logger);
    }
    for (const auto& raw : loaded->rule_based_segments) {
        split::runtime::ParseStoredRuleBasedSegment(raw.dump(-1, ' ', false, Json::error_handler_t::replace), logger);
    }
    return 0;
}
