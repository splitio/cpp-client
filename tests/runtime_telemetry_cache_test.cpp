#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "check.hpp"
#include "client_side/cache.hpp"
#include "runtime/telemetry.hpp"

using namespace split::runtime;
using split::core::Json;

SPLIT_TEST(telemetry_millisecond_latencies_use_microsecond_bucket_bounds) {
    CHECK_EQ(LatencyBucket(1000), static_cast<std::size_t>(0));
    CHECK_EQ(LatencyBucket(1001), static_cast<std::size_t>(1));
    TelemetryStorage telemetry;
    telemetry.RecordLatency(Operation::TrackCall(), 900);
    telemetry.RecordSyncLatency(HttpResource::kToken, 900);
    const Json stats = telemetry.PopUsageStats({});
    CHECK(stats["mL"]["tr"][17] == 1);
    CHECK(stats["hL"]["to"][17] == 1);
    CHECK(stats["mL"]["tr"][0] == 0);
    CHECK(stats["hL"]["to"][0] == 0);
}

SPLIT_TEST(device_cache_concurrent_writers_use_unique_private_temp_files) {
    const auto directory =
        std::filesystem::temp_directory_path() / ("split-cache-test-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(directory);
    CacheConfig config;
    config.directory = directory.string();
    std::vector<std::unique_ptr<DeviceCache>> writers;
    for (int i = 0; i < 4; ++i) {
        auto cache = std::make_unique<DeviceCache>(config, std::vector<std::string>{"sdk", "dev", ""}, Logger{});
        SplitChanges page;
        page.ff.d = {Json{{"name", "flag-" + std::to_string(i)}, {"status", "ACTIVE"}}};
        page.ff.t = 5;
        page.rbs.t = 2;
        cache->RecordFlags(page, false);
        MembershipState memberships;
        memberships.segments = {"s1"};
        memberships.segments_change_number = 9;
        cache->RecordMemberships(memberships);
        writers.push_back(std::move(cache));
    }
    std::vector<std::thread> threads;
    for (auto& writer : writers) threads.emplace_back([&] { writer->SaveIfDue(true, 1'000'000); });
    for (auto& thread : threads) thread.join();

    DeviceCache reader(config, {"sdk", "dev", ""}, Logger{});
    const auto loaded = reader.Load(1'001'000);
    CHECK(loaded.has_value());
    if (loaded) CHECK_EQ(loaded->flags.size(), static_cast<std::size_t>(1));
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        CHECK(entry.path().filename().string().find(".tmp.") == std::string::npos);
    }
#ifndef _WIN32
    struct stat info{};
    CHECK_EQ(::stat(reader.path().c_str(), &info), 0);
    CHECK_EQ(static_cast<unsigned int>(info.st_mode & 0777), 0600u);
#endif
    std::filesystem::remove_all(directory);
}

// A missing cache file is the normal first run and is silent; any other filesystem error is reported.
SPLIT_TEST(device_cache_load_reports_filesystem_errors_other_than_a_missing_file) {
    const auto directory =
        std::filesystem::temp_directory_path() / ("split-cache-test-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(directory);
    std::vector<std::string> lines;
    Logger logger([&lines](LogLevel, const std::string& message) { lines.push_back(message); });

    CacheConfig missing;
    missing.directory = (directory / "absent-parent" / "cache").string();
    DeviceCache first_run(missing, {"sdk", "dev", ""}, logger);
    CHECK(!first_run.Load(1'000'000).has_value());
    CHECK(lines.empty());

    // The cache directory is a regular file, so the cache path cannot be reached (not a directory).
    const auto blocker = directory / "not-a-directory";
    {
        std::ofstream(blocker.string()) << "x";
    }
    CacheConfig unreachable;
    unreachable.directory = blocker.string();
    DeviceCache broken(unreachable, {"sdk", "dev", ""}, logger);
    CHECK(!broken.Load(1'000'000).has_value());
    CHECK_EQ(lines.size(), static_cast<std::size_t>(1));
    if (!lines.empty()) CHECK(lines[0].find("could not read the cache file (") != std::string::npos);

    // A regular file above, rather than exactly at, the configured directory is also a path error.
    lines.clear();
    CacheConfig nested_unreachable;
    nested_unreachable.directory = (blocker / "child" / "cache").string();
    DeviceCache nested_broken(nested_unreachable, {"sdk", "dev", ""}, logger);
    CHECK(!nested_broken.Load(1'000'000).has_value());
    CHECK_EQ(lines.size(), static_cast<std::size_t>(1));
    if (!lines.empty()) CHECK(lines[0].find("could not read the cache file (") != std::string::npos);
    std::filesystem::remove_all(directory);
}

SPLIT_TEST(device_cache_load_error_preserves_unexpected_ancestor_probe_failures) {
    const auto missing = std::make_error_code(std::errc::no_such_file_or_directory);
    const auto denied = detail::CacheLoadError(
        "/tmp/cache/file.json", missing, +[](const std::filesystem::path&, std::error_code& ec) {
            ec = std::make_error_code(std::errc::permission_denied);
            return std::filesystem::file_status{};
        });
    CHECK(denied.has_value());
    if (denied) CHECK_EQ(denied->value(), static_cast<int>(std::errc::permission_denied));

    const auto absent = detail::CacheLoadError(
        "/tmp/cache/file.json", missing, +[](const std::filesystem::path&, std::error_code& ec) {
            ec = std::make_error_code(std::errc::no_such_file_or_directory);
            return std::filesystem::file_status{};
        });
    CHECK(!absent.has_value());
}
