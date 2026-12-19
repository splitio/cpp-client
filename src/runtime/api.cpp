#include "runtime/api.hpp"

#include "core/error.hpp"

namespace split::runtime {

namespace {

constexpr std::int64_t kProxyCheckIntervalMs = 24LL * 60 * 60 * 1000;

bool Success(long status) { return status >= 200 && status < 300; }

core::Json ParseObject(const std::string& body, const char* what) {
    core::Json doc;
    try {
        doc = core::Json::parse(body);
    } catch (const core::Json::exception& e) {
        throw core::ParseError(std::string("invalid ") + what + " body: " + e.what());
    }
    if (!doc.is_object()) throw core::ParseError(std::string("invalid ") + what + " body: not an object");
    return doc;
}

// serde `#[serde(default)]` list: missing is empty, present must be an array.
const core::Json* List(const core::Json& object, const char* name) {
    const auto it = object.find(name);
    if (it == object.end()) return nullptr;
    core::field::RequireArray(*it, name);
    return &*it;
}

Changes ParseChanges(const core::Json& object, const char* list_name, const char* since, const char* till) {
    Changes out;
    if (const core::Json* d = List(object, list_name)) out.d.assign(d->begin(), d->end());
    out.s = core::field::AsI64(core::field::Required(object, since), since);
    out.t = core::field::AsI64(core::field::Required(object, till), till);
    return out;
}

std::vector<std::string> Strings(const core::Json& object, const char* name) {
    std::vector<std::string> out;
    if (const core::Json* items = List(object, name)) {
        for (const auto& item : *items) out.push_back(core::field::AsString(item, name));
    }
    return out;
}

Query WithOptions(Query query, const FetchOptions& options) {
    if (options.sets) query.emplace_back("sets", *options.sets);
    if (options.till) query.emplace_back("till", std::to_string(*options.till));
    return query;
}

Headers WithCacheControl(Headers headers, const FetchOptions& options) {
    if (options.cache_control) headers.emplace_back("Cache-Control", "no-cache");
    return headers;
}

FlagsFetch V11Fetch(const HttpResponse& response) {
    try {
        return FlagsFetch{ParseSplitChangesV11(response.body), false};
    } catch (const core::ParseError& e) {
        throw ApiError(response.status, e.what());
    }
}

}  // namespace

SplitChanges ParseSplitChanges(const std::string& body) {
    const core::Json doc = ParseObject(body, "splitChanges");
    SplitChanges out;
    const core::Json& ff = core::field::Required(doc, "ff");
    core::field::RequireObject(ff, "ff");
    out.ff = ParseChanges(ff, "d", "s", "t");
    const auto rbs = doc.find("rbs");
    if (rbs != doc.end()) {
        core::field::RequireObject(*rbs, "rbs");
        out.rbs = ParseChanges(*rbs, "d", "s", "t");
    }
    return out;
}

SplitChanges ParseSplitChangesV11(const std::string& body) {
    const core::Json doc = ParseObject(body, "splitChanges");
    SplitChanges out;
    out.ff = ParseChanges(doc, "splits", "since", "till");
    return out;
}

SegmentChanges ParseSegmentChanges(const std::string& body) {
    const core::Json doc = ParseObject(body, "segmentChanges");
    SegmentChanges out;
    out.added = Strings(doc, "added");
    out.removed = Strings(doc, "removed");
    out.since = core::field::AsI64(core::field::Required(doc, "since"), "since");
    out.till = core::field::AsI64(core::field::Required(doc, "till"), "till");
    return out;
}

namespace {

std::vector<std::string> MembershipNames(const core::Json& doc, const char* name,
                                         std::optional<std::int64_t>& change_number) {
    const core::Json& ns = core::field::Required(doc, name);
    core::field::RequireObject(ns, name);
    const core::Json& k = core::field::Required(ns, "k");
    core::field::RequireArray(k, "k");
    std::vector<std::string> out;
    out.reserve(k.size());
    for (const auto& item : k) {
        core::field::RequireObject(item, "k");
        std::string segment = core::field::AsString(core::field::Required(item, "n"), "n");
        if (segment.empty()) throw core::ParseError(std::string("invalid memberships body: empty name in ") + name);
        out.push_back(std::move(segment));
    }
    change_number = core::field::OptionalI64(ns, "cn");
    return out;
}

}  // namespace

Memberships ParseMemberships(const std::string& body) {
    const core::Json doc = ParseObject(body, "memberships");
    Memberships out;
    out.segments = MembershipNames(doc, "ms", out.segments_change_number);
    out.large_segments = MembershipNames(doc, "ls", out.large_segments_change_number);
    return out;
}

SplitsApi::SplitsApi(HttpClient http, std::string base, const SdkMetadata& metadata, Logger logger, WallClock clock)
    : http_(std::move(http)),
      base_(std::move(base)),
      metadata_(metadata.headers()),
      logger_(logger.WithComponent("sync:flags")),
      clock_(clock ? std::move(clock) : WallClock(NowMs)) {}

std::string SplitsApi::SpecVersion() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return version_;
}

HttpResponse SplitsApi::Get(const std::string& version, std::int64_t since, std::optional<std::int64_t> rb_since,
                            const FetchOptions& options) const {
    Query query{{"s", version}, {"since", std::to_string(since)}};
    if (rb_since) query.emplace_back("rbSince", std::to_string(*rb_since));
    try {
        return http_.Get(base_, "splitChanges", WithOptions(std::move(query), options),
                         WithCacheControl(metadata_, options));
    } catch (const HttpError& e) {
        throw ApiError(std::nullopt, e.what());
    }
}

FlagsFetch SplitsApi::Fetch(std::int64_t since, std::int64_t rb_since, const FetchOptions& options) {
    std::string version;
    bool reset = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (version_ == kSpec11 && clock_() - last_proxy_check_ms_ >= kProxyCheckIntervalMs) {
            logger_.Info(std::string("Switching to new Feature flag spec (") + kSpecVersion + ") and fetching.");
            version_ = kSpecVersion;
        }
        version = version_;
        reset = version == kSpecVersion && last_proxy_check_ms_ != 0;
    }
    const bool latest = version == kSpecVersion;
    // Stored definitions are replaced on a spec reset, so it needs a full snapshot, not a delta.
    const std::int64_t request_since = reset ? -1 : since;
    const HttpResponse response = Get(
        version, request_since, latest ? std::optional<std::int64_t>(reset ? -1 : rb_since) : std::nullopt, options);
    if (Success(response.status)) {
        if (!latest) return V11Fetch(response);
        SplitChanges parsed;
        try {
            parsed = ParseSplitChanges(response.body);
        } catch (const core::ParseError& e) {
            throw ApiError(response.status, e.what());
        }
        std::lock_guard<std::mutex> lock(mutex_);
        last_proxy_check_ms_ = 0;
        return FlagsFetch{std::move(parsed), reset};
    }
    // The caller that gives up reports the failure once; the layers below log at DEBUG.
    if (response.status == 414) {
        logger_.Debug(
            "Error fetching feature flags; the amount of flag sets provided are too big, causing uri length error.");
    }
    if (base_ != kSdkUrl && response.status == 400 && latest) {
        logger_.Warning(std::string("Detected proxy response error, changing spec version from ") + kSpecVersion +
                        " to " + kSpec11 + " and re-fetching.");
        {
            std::lock_guard<std::mutex> lock(mutex_);
            version_ = kSpec11;
            last_proxy_check_ms_ = clock_();
        }
        const HttpResponse old = Get(kSpec11, since, std::nullopt, options);
        if (Success(old.status)) return V11Fetch(old);
        throw ApiError(old.status, "feature flags request failed");
    }
    // A fixed reason, as for segments and memberships: the response body can echo user data into the logs.
    throw ApiError(response.status, "feature flags request failed");
}

SegmentsApi::SegmentsApi(HttpClient http, std::string base, const SdkMetadata& metadata)
    : http_(std::move(http)), base_(std::move(base)), metadata_(metadata.headers()) {}

SegmentChanges SegmentsApi::Fetch(const std::string& name, std::int64_t since, const FetchOptions& options) const {
    HttpResponse response;
    try {
        response = http_.Get(base_, "segmentChanges/" + name, WithOptions({{"since", std::to_string(since)}}, options),
                             WithCacheControl(metadata_, options));
    } catch (const HttpError& e) {
        throw ApiError(std::nullopt, e.what());
    }
    if (!Success(response.status)) throw ApiError(response.status, "segment request failed");
    try {
        return ParseSegmentChanges(response.body);
    } catch (const core::ParseError& e) {
        throw ApiError(response.status, e.what());
    }
}

MembershipsApi::MembershipsApi(HttpClient http, std::string base, const SdkMetadata& metadata)
    : http_(std::move(http)), base_(std::move(base)), metadata_(metadata.headers()) {}

Memberships MembershipsApi::Fetch(const std::string& key, const FetchOptions& options) const {
    if (key.empty()) throw ApiError(std::nullopt, "memberships: empty key");
    HttpResponse response;
    try {
        response =
            http_.GetPath(base_, {"memberships", key}, WithOptions({}, options), WithCacheControl(metadata_, options));
    } catch (const HttpError& e) {
        throw ApiError(std::nullopt, e.what());
    }
    // The body and URL name the key; neither goes into the error.
    if (!Success(response.status)) throw ApiError(response.status, "memberships request failed");
    try {
        return ParseMemberships(response.body);
    } catch (const core::ParseError&) {
        throw ApiError(response.status, "invalid memberships response");
    } catch (const core::Json::exception&) {
        throw ApiError(response.status, "invalid memberships response");
    }
}

}  // namespace split::runtime

namespace split::runtime {

AuthApi::AuthApi(HttpClient http, std::string base, const SdkMetadata& metadata, Logger logger,
                 QueryProvider extra_query)
    : http_(std::move(http)),
      base_(std::move(base)),
      metadata_(metadata.headers()),
      logger_(logger.WithComponent("sync:auth")),
      extra_query_(std::move(extra_query)) {}

AuthApi::AuthApi(HttpClient http, std::string base, const SdkMetadata& metadata, Logger logger, Query extra_query)
    : AuthApi(std::move(http), std::move(base), metadata, std::move(logger),
              QueryProvider([query = std::move(extra_query)] { return query; })) {}

core::Token AuthApi::Authenticate() const {
    HttpResponse response;
    try {
        Query query{{"s", kSpecVersion}};
        if (extra_query_) {
            const Query extra = extra_query_();
            query.insert(query.end(), extra.begin(), extra.end());
        }
        response = http_.Get(base_, "v2/auth", query, metadata_);
    } catch (const HttpError& e) {
        // The caller logs the error: a request that Destroy() aborted is not one.
        logger_.Debug(std::string("Exception information: ") + e.what());
        throw ApiError(std::nullopt, e.what());
    }
    // Authentication responses may contain credentials, including in parse failures.
    if (!Success(response.status)) throw ApiError(response.status, "authentication request failed");
    try {
        return core::Token::FromAuthResponse(response.body);
    } catch (const core::ParseError&) {
        throw ApiError(response.status, "invalid authentication response");
    }
}

}  // namespace split::runtime
