#include "client_side/cache.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <system_error>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

namespace split::runtime {

namespace {

namespace fs = std::filesystem;

constexpr std::int64_t kDayMs = 24LL * 60 * 60 * 1000;

std::uint64_t Fnv1a(const std::vector<std::string>& parts) {
    std::uint64_t hash = 1469598103934665603ULL;
    auto mix = [&](unsigned char c) {
        hash ^= c;
        hash *= 1099511628211ULL;
    };
    for (const auto& part : parts) {
        for (const char c : part) mix(static_cast<unsigned char>(c));
        mix(0);
    }
    return hash;
}

std::string Hex(std::uint64_t value) {
    char buffer[17];
    std::snprintf(buffer, sizeof buffer, "%016llx", static_cast<unsigned long long>(value));
    return buffer;
}

std::string SanitizePrefix(const std::string& prefix) {
    std::string out;
    for (const char c : prefix) {
        const bool ok =
            (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (ok) out.push_back(c);
    }
    return out;
}

core::Json NamesToJson(const NameSet& names) {
    core::Json array = core::Json::array();
    for (const auto& name : names) array.push_back(name);
    return array;
}

NameSet JsonToNames(const core::Json& value) {
    NameSet names;
    if (!value.is_array()) return names;
    for (const auto& item : value) {
        if (item.is_string()) names.insert(item.get<std::string>());
    }
    return names;
}

core::Json OptionalNumber(const std::optional<std::int64_t>& value) {
    return value ? core::Json(*value) : core::Json(nullptr);
}

void WriteNewFile(const fs::path& path, const std::string& contents) {
#ifndef _WIN32
    int fd;
    do {
        fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) throw std::runtime_error("cannot open " + path.string() + ": " + std::strerror(errno));
    try {
        std::size_t offset = 0;
        while (offset < contents.size()) {
            const auto written = ::write(fd, contents.data() + offset, contents.size() - offset);
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) throw std::runtime_error("cannot write " + path.string() + ": " + std::strerror(errno));
            offset += static_cast<std::size_t>(written);
        }
        if (::close(fd) != 0) {
            fd = -1;
            throw std::runtime_error("cannot close " + path.string() + ": " + std::strerror(errno));
        }
        fd = -1;
    } catch (...) {
        if (fd >= 0) ::close(fd);
        throw;
    }
#else
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot open " + path.string());
        out << contents;
        out.flush();
        if (!out) throw std::runtime_error("cannot write " + path.string());
    }
    std::error_code ec;
    fs::permissions(path, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
    if (ec) throw std::runtime_error("cannot restrict permissions on " + path.string() + ": " + ec.message());
#endif
}

std::optional<std::int64_t> NumberOrNone(const core::Json& value) {
    if (value.is_number_integer()) return value.get<std::int64_t>();
    return std::nullopt;
}

std::int64_t IntegerAt(const core::Json& object, const char* name, std::int64_t fallback) {
    const auto it = object.find(name);
    if (it != object.end() && it->is_number_integer()) return it->get<std::int64_t>();
    return fallback;
}

}  // namespace

namespace detail {

std::optional<std::error_code> CacheLoadError(const fs::path& path, std::error_code error, CacheStatusProbe probe) {
    if (error != std::errc::no_such_file_or_directory) return error;
    if (probe == nullptr) return std::make_error_code(std::errc::invalid_argument);
    fs::path current = path.parent_path();
    while (!current.empty()) {
        std::error_code probe_error;
        const auto status = probe(current, probe_error);
        if (probe_error == std::errc::no_such_file_or_directory) {
            const fs::path parent = current.parent_path();
            if (parent == current) break;
            current = parent;
            continue;
        }
        if (probe_error) return probe_error;
        if (fs::exists(status)) {
            if (!fs::is_directory(status)) return error;
            return std::nullopt;
        }
        const fs::path parent = current.parent_path();
        if (parent == current) break;
        current = parent;
    }
    return std::nullopt;
}

}  // namespace detail

DeviceCache::DeviceCache(CacheConfig config, const std::vector<std::string>& identity, Logger logger)
    : config_(std::move(config)), logger_(logger.WithComponent("cache")) {
    if (config_.expiration < std::chrono::hours(24)) {
        logger_.Warning("device cache expiration of " + std::to_string(config_.expiration.count()) +
                        " hours is below the minimum, using 24 hours");
        config_.expiration = std::chrono::hours(24);
    }
    // Ten years: converting a larger duration (hours::max()) to milliseconds would overflow.
    if (config_.expiration > std::chrono::hours(24 * 365 * 10)) {
        logger_.Warning("device cache expiration of " + std::to_string(config_.expiration.count()) +
                        " hours is above the maximum, using ten years");
        config_.expiration = std::chrono::hours(24 * 365 * 10);
    }
    fingerprint_ = Hex(Fnv1a(identity));
    const std::string prefix = SanitizePrefix(config_.prefix);
    path_ =
        (fs::path(config_.directory) / ((prefix.empty() ? "" : prefix + "-") + "split-cache-" + fingerprint_ + ".json"))
            .string();
}

std::optional<SnapshotCache::Loaded> DeviceCache::Load(std::int64_t now_ms) {
    try {
        std::error_code ec;
        const auto size = fs::file_size(path_, ec);
        if (ec) {
            // Windows can report a path beneath a regular file as "not found" rather than "not a directory".
            // Confirmed absence is silent; nested blockers and probe failures retain their actual error.
            const auto load_error = detail::CacheLoadError(fs::path(path_), ec, &fs::status);
            if (load_error) {
                logger_.Warning("could not read the cache file (" + load_error->message() + "); starting without it");
            }
            return std::nullopt;
        }
        if (size > kMaxFileBytes) {
            logger_.Warning("the cache file is larger than " + std::to_string(kMaxFileBytes) + " bytes; ignoring it");
            return std::nullopt;
        }
        std::ifstream in(path_, std::ios::binary);
        if (!in) {
            logger_.Warning("could not open the cache file; starting without it");
            return std::nullopt;
        }
        std::stringstream buffer;
        buffer << in.rdbuf();
        const core::Json doc = core::Json::parse(buffer.str(), nullptr, false);
        if (!doc.is_object() || IntegerAt(doc, "v", 0) != kFormatVersion) {
            logger_.Info("the cache file has an unknown format; ignoring it");
            return std::nullopt;
        }
        const auto fp = doc.find("fp");
        if (fp == doc.end() || !fp->is_string() || fp->get<std::string>() != fingerprint_) {
            logger_.Info("the cache file belongs to another key or flag sets filter; ignoring it");
            return std::nullopt;
        }
        const std::int64_t saved = IntegerAt(doc, "saved", 0);
        const std::int64_t cleared = IntegerAt(doc, "cleared", 0);
        std::lock_guard<std::mutex> lock(mutex_);
        cleared_ms_ = cleared;
        if (config_.clear_on_init && now_ms - cleared >= kDayMs) {
            cleared_ms_ = now_ms;
            logger_.Info("clear_on_init: discarding the cache");
            return std::nullopt;
        }
        const std::int64_t age = now_ms - saved;
        if (saved <= 0 || age < 0 ||
            age > std::chrono::duration_cast<std::chrono::milliseconds>(config_.expiration).count()) {
            logger_.Info("the cache has expired; ignoring it");
            return std::nullopt;
        }
        const auto ff = doc.find("ff");
        const auto rbs = doc.find("rbs");
        const auto m = doc.find("m");
        if (ff == doc.end() || !ff->is_object() || rbs == doc.end() || !rbs->is_object() || m == doc.end() ||
            !m->is_object()) {
            logger_.Info("the cache file is incomplete; ignoring it");
            return std::nullopt;
        }
        Loaded loaded;
        loaded.saved_ms = saved;
        loaded.flags_till = IntegerAt(*ff, "t", -1);
        loaded.rule_based_segments_till = IntegerAt(*rbs, "t", -1);
        if (loaded.flags_till < 0) {
            logger_.Info("the cache file has no feature flag change number; ignoring it");
            return std::nullopt;
        }
        if (const auto d = ff->find("d"); d != ff->end() && d->is_array()) {
            for (const auto& raw : *d) loaded.flags.push_back(raw);
        }
        if (const auto d = rbs->find("d"); d != rbs->end() && d->is_array()) {
            for (const auto& raw : *d) loaded.rule_based_segments.push_back(raw);
        }
        loaded.memberships.segments = JsonToNames(m->value("s", core::Json::array()));
        loaded.memberships.large_segments = JsonToNames(m->value("l", core::Json::array()));
        loaded.memberships.segments_change_number = NumberOrNone(m->value("sc", core::Json(nullptr)));
        loaded.memberships.large_segments_change_number = NumberOrNone(m->value("lc", core::Json(nullptr)));

        // Seed the recorder so the next save keeps what was loaded until the sync updates it.
        for (const auto& raw : loaded.flags) {
            if (raw.is_object() && raw.contains("name") && raw["name"].is_string())
                flags_[raw["name"].get<std::string>()] = raw;
        }
        for (const auto& raw : loaded.rule_based_segments) {
            if (raw.is_object() && raw.contains("name") && raw["name"].is_string()) {
                rule_based_segments_[raw["name"].get<std::string>()] = raw;
            }
        }
        flags_till_ = loaded.flags_till;
        rule_based_segments_till_ = loaded.rule_based_segments_till;
        memberships_ = loaded.memberships;
        return loaded;
    } catch (const std::exception& e) {
        logger_.Warning(std::string("could not read the cache: ") + e.what());
        return std::nullopt;
    }
}

void DeviceCache::RecordFlags(const SplitChanges& changes, bool clear) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (clear) {
        flags_.clear();
        rule_based_segments_.clear();
    }
    auto apply = [](std::map<std::string, core::Json>& into, const std::vector<core::Json>& pages) {
        for (const auto& raw : pages) {
            if (!raw.is_object()) continue;
            const auto name = raw.find("name");
            if (name == raw.end() || !name->is_string()) continue;
            const auto status = raw.find("status");
            if (status != raw.end() && status->is_string() && status->get<std::string>() != "ACTIVE") {
                into.erase(name->get<std::string>());
            } else {
                into[name->get<std::string>()] = raw;
            }
        }
    };
    apply(flags_, changes.ff.d);
    apply(rule_based_segments_, changes.rbs.d);
    if (changes.ff.t >= 0) flags_till_ = changes.ff.t;
    if (changes.rbs.t >= 0) rule_based_segments_till_ = changes.rbs.t;
    dirty_ = true;
}

void DeviceCache::RecordKill(const std::string& name, const std::string& default_treatment,
                             std::int64_t change_number) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = flags_.find(name);
    if (it == flags_.end() || !it->second.is_object()) return;
    it->second["killed"] = true;
    it->second["defaultTreatment"] = default_treatment;
    it->second["changeNumber"] = change_number;
    dirty_ = true;
}

void DeviceCache::RecordMemberships(const MembershipState& memberships) {
    std::lock_guard<std::mutex> lock(mutex_);
    memberships_ = memberships;
    dirty_ = true;
}

void DeviceCache::SaveIfDue(bool force, std::int64_t now_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!dirty_ || !memberships_ || flags_till_ < 0) return;
    if (!force && saved_once_ && now_ms - last_save_ms_ < kMinSaveInterval.count()) return;
    if (WriteLocked(now_ms)) {
        dirty_ = false;
        saved_once_ = true;
        last_save_ms_ = now_ms;
        write_error_logged_ = false;
    }
}

bool DeviceCache::WriteLocked(std::int64_t now_ms) {
    try {
        core::Json doc;
        doc["v"] = kFormatVersion;
        doc["fp"] = fingerprint_;
        doc["saved"] = now_ms;
        doc["cleared"] = cleared_ms_;
        core::Json flags = core::Json::array();
        for (const auto& [name, raw] : flags_) flags.push_back(raw);
        core::Json rbs = core::Json::array();
        for (const auto& [name, raw] : rule_based_segments_) rbs.push_back(raw);
        doc["ff"] = {{"t", flags_till_}, {"d", std::move(flags)}};
        doc["rbs"] = {{"t", rule_based_segments_till_}, {"d", std::move(rbs)}};
        doc["m"] = {{"s", NamesToJson(memberships_->segments)},
                    {"l", NamesToJson(memberships_->large_segments)},
                    {"sc", OptionalNumber(memberships_->segments_change_number)},
                    {"lc", OptionalNumber(memberships_->large_segments_change_number)}};

        fs::path target(path_);
        std::error_code ec;
        fs::create_directories(target.parent_path(), ec);
        static std::atomic<std::uint64_t> sequence{0};
        const fs::path tmp =
            target.string() + ".tmp." + std::to_string(std::random_device{}()) + "." + std::to_string(sequence++);
        try {
            WriteNewFile(tmp, doc.dump());
        } catch (...) {
            fs::remove(tmp, ec);
            throw;
        }
        fs::rename(tmp, target, ec);
        if (ec) {
            // Platforms where rename cannot replace an existing file.
            fs::remove(target, ec);
            ec.clear();
            fs::rename(tmp, target, ec);
            if (ec) {
                fs::remove(tmp, ec);
                throw std::runtime_error("cannot replace " + path_);
            }
        }
        return true;
    } catch (const std::exception& e) {
        if (!write_error_logged_) {
            logger_.Warning(std::string("could not save the cache: ") + e.what() + "; evaluation is not affected");
            write_error_logged_ = true;
        }
        return false;
    }
}

}  // namespace split::runtime
