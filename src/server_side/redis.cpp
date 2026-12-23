#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "server_side/redis.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <map>
#include <mutex>
#include <type_traits>
#include <utility>

#ifdef _WIN32
// Winsock provides the timeval definition that hiredis otherwise only forward-declares on Windows.
#include <winsock2.h>
#else
#include <poll.h>
#include <sys/socket.h>
#endif

// hiredis headers use C99 flexible array members.
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4200)
#endif
#include <hiredis/hiredis.h>
#ifdef SPLIT_REDIS_TLS
#include <hiredis/hiredis_ssl.h>
#endif
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#include "core/pycompat.hpp"

namespace split::runtime {

namespace {

// Items per RPUSH.
constexpr std::size_t kMaxPush = 1000;
// MOVED redirections followed for one request.
constexpr int kMaxRedirects = 5;

timeval ToTimeval(std::chrono::milliseconds ms) {
    timeval tv{};
    tv.tv_sec = static_cast<decltype(tv.tv_sec)>(ms.count() / 1000);
    tv.tv_usec = static_cast<decltype(tv.tv_usec)>((ms.count() % 1000) * 1000);
    return tv;
}

RedisReply CopyReply(const redisReply* r) {
    RedisReply out;
    if (r == nullptr) return out;
    switch (r->type) {
        case REDIS_REPLY_STRING:
        case REDIS_REPLY_VERB:
        case REDIS_REPLY_BIGNUM:
            out.type = RedisReply::Type::kString;
            out.str.assign(r->str, r->len);
            break;
        case REDIS_REPLY_STATUS:
            out.type = RedisReply::Type::kStatus;
            out.str.assign(r->str, r->len);
            break;
        case REDIS_REPLY_ERROR:
            out.type = RedisReply::Type::kError;
            out.str.assign(r->str, r->len);
            break;
        case REDIS_REPLY_INTEGER:
        case REDIS_REPLY_BOOL:
            out.type = RedisReply::Type::kInteger;
            out.integer = r->integer;
            break;
        case REDIS_REPLY_ARRAY:
        case REDIS_REPLY_SET:
        case REDIS_REPLY_MAP:
        case REDIS_REPLY_PUSH:
            out.type = RedisReply::Type::kArray;
            for (std::size_t i = 0; i < r->elements; ++i) out.elements.push_back(CopyReply(r->element[i]));
            break;
        default: break;
    }
    return out;
}

std::string Decode(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out.push_back(static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16)));
            i += 2;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

int ParsePort(const std::string& text) {
    char* end = nullptr;
    const long v = std::strtol(text.c_str(), &end, 10);
    if (text.empty() || end != text.c_str() + text.size() || v <= 0 || v > 65535) {
        throw StoreError("invalid Redis port " + text);
    }
    return static_cast<int>(v);
}

// "MOVED <slot> <host>:<port>" or "ASK <slot> <host>:<port>", by `kind` ("MOVED " or "ASK ").
std::optional<std::pair<std::string, int>> Redirection(const RedisReply& r, const char* kind) {
    if (r.type != RedisReply::Type::kError || r.str.rfind(kind, 0) != 0) return std::nullopt;
    const auto space = r.str.rfind(' ');
    const auto colon = r.str.rfind(':');
    if (space == std::string::npos || colon == std::string::npos || colon < space) return std::nullopt;
    std::string host = r.str.substr(space + 1, colon - space - 1);
    if (host.empty()) return std::nullopt;
    try {
        return std::make_pair(std::move(host), ParsePort(r.str.substr(colon + 1)));
    } catch (const StoreError&) {
        return std::nullopt;
    }
}

bool Readonly(const RedisReply& r) { return r.type == RedisReply::Type::kError && r.str.rfind("READONLY", 0) == 0; }

// An idle connection with something to read was closed or reset by the server (or, on TLS,
// may only hold protocol data, so only an end of stream counts there).
bool ClosedWhileIdle(const redisContext* c, bool tls) {
#ifdef _WIN32
    (void)c;
    (void)tls;
    return false;
#else
    pollfd p{};
    p.fd = c->fd;
    p.events = POLLIN;
    const int ready = ::poll(&p, 1, 0);
    if (ready < 0) return true;
    if (ready == 0) return false;
    if ((p.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0 || !tls) return true;
    char byte = 0;
    const auto n = ::recv(c->fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
    return n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK);
#endif
}

void ValidateHashTag(const std::string& tag) {
    const bool ok = tag.size() >= 3 && tag.front() == '{' && tag.back() == '}' &&
                    std::count(tag.begin(), tag.end(), '{') == 1 && std::count(tag.begin(), tag.end(), '}') == 1;
    if (!ok) throw StoreError("invalid cluster key hash tag \"" + tag + "\": it must look like {tag}");
}

#ifdef SPLIT_REDIS_TLS
// hiredis 1.5 added redisSSLOptions::verify_name; older releases only check the CA chain.
template <typename T, typename = void>
struct HasVerifyName : std::false_type {};
template <typename T>
struct HasVerifyName<T, std::void_t<decltype(std::declval<T&>().verify_name)>> : std::true_type {};

template <typename T>
void SetVerifyName(T& options, const char* name) {
    if constexpr (HasVerifyName<T>::value) options.verify_name = name;
}
#endif

}  // namespace

bool RedisTlsVerifiesIdentity() {
#ifdef SPLIT_REDIS_TLS
    return HasVerifyName<redisSSLOptions>::value;
#else
    return false;
#endif
}

RedisUrl ParseRedisUrl(const std::string& url) {
    RedisUrl out;
    std::string rest;
    if (url.rfind("redis://", 0) == 0) {
        rest = url.substr(8);
    } else if (url.rfind("rediss://", 0) == 0) {
        out.tls = true;
        rest = url.substr(9);
    } else {
        throw StoreError("Redis URL must start with redis:// or rediss://");
    }
    const auto slash = rest.find('/');
    std::string authority = rest.substr(0, slash);
    if (slash != std::string::npos) {
        std::string path = rest.substr(slash + 1);
        path = path.substr(0, path.find('?'));
        if (!path.empty()) {
            char* end = nullptr;
            const long db = std::strtol(path.c_str(), &end, 10);
            if (end != path.c_str() + path.size() || db < 0) throw StoreError("invalid Redis database");
            out.db = static_cast<int>(db);
        }
    }
    const auto at = authority.rfind('@');
    if (at != std::string::npos) {
        const std::string userinfo = authority.substr(0, at);
        authority = authority.substr(at + 1);
        const auto colon = userinfo.find(':');
        if (colon == std::string::npos) {
            if (!userinfo.empty()) out.username = Decode(userinfo);
        } else {
            if (colon > 0) out.username = Decode(userinfo.substr(0, colon));
            out.password = Decode(userinfo.substr(colon + 1));
        }
    }
    if (!authority.empty() && authority.front() == '[') {
        const auto close = authority.find(']');
        if (close == std::string::npos) throw StoreError("invalid Redis URL host");
        out.host = authority.substr(1, close - 1);
        if (close + 1 < authority.size() && authority[close + 1] == ':')
            out.port = ParsePort(authority.substr(close + 2));
    } else {
        const auto colon = authority.rfind(':');
        out.host = authority.substr(0, colon);
        if (colon != std::string::npos) out.port = ParsePort(authority.substr(colon + 1));
    }
    if (out.host.empty()) throw StoreError("Redis URL has no host");
    return out;
}

struct RedisBackend::Conn {
    redisContext* c = nullptr;
    ~Conn() {
        if (c != nullptr) redisFree(c);
    }
    bool Ok() const { return c != nullptr && c->err == 0; }
    std::string Error() const { return c == nullptr ? "out of memory" : std::string(c->errstr); }
};

// hiredis binds the expected certificate identity to the SSL context, so verified TLS keeps one
// context per identity: the explicit server_name, or else each endpoint's own host (configured
// nodes, the master a sentinel names, the node a MOVED reply names).
struct RedisBackend::Tls {
#ifdef SPLIT_REDIS_TLS
    RedisConfig::Tls config;
    std::mutex mutex;
    std::map<std::string, redisSSLContext*> contexts;

    ~Tls() {
        for (auto& entry : contexts) redisFreeSSLContext(entry.second);
    }

    std::string Identity(const std::string& host) const {
        if (config.insecure) return "";
        return config.server_name ? *config.server_name : host;
    }

    redisSSLContext* context(const std::string& host) {
        const std::string name = Identity(host);
        std::lock_guard<std::mutex> lock(mutex);
        const auto found = contexts.find(name);
        if (found != contexts.end()) return found->second;
        redisSSLOptions options{};
        options.cacert_filename = config.ca_cert_file ? config.ca_cert_file->c_str() : nullptr;
        options.cert_filename = config.client_cert_file ? config.client_cert_file->c_str() : nullptr;
        options.private_key_filename = config.client_key_file ? config.client_key_file->c_str() : nullptr;
        options.server_name = config.server_name ? config.server_name->c_str() : nullptr;
        options.verify_mode = config.insecure ? REDIS_SSL_VERIFY_NONE : REDIS_SSL_VERIFY_PEER;
        if (!config.insecure) SetVerifyName(options, name.c_str());
        redisSSLContextError error = REDIS_SSL_CTX_NONE;
        redisSSLContext* created = redisCreateSSLContextWithOptions(&options, &error);
        if (created == nullptr) {
            throw StoreError("Redis TLS setup for " + (name.empty() ? host : name) +
                             " failed: " + redisSSLContextGetError(error));
        }
        contexts.emplace(name, created);
        return created;
    }
#endif
};

RedisBackend::RedisBackend(const RedisConfig& config, Logger logger)
    : config_(config), logger_(logger.WithComponent("redis")) {
    prefix_ = config_.prefix.value_or("");
    bool tls = config_.tls.has_value();
    switch (config_.topology) {
        case RedisConfig::Topology::kSingle:
            host_ = config_.host;
            port_ = config_.port;
            break;
        case RedisConfig::Topology::kUrl: {
            const RedisUrl u = ParseRedisUrl(config_.url);
            host_ = u.host;
            port_ = u.port;
            url_tls_ = u.tls;
            url_username_ = u.username;
            url_password_ = u.password;
            url_db_ = u.db;
            tls = tls || u.tls;
            break;
        }
        case RedisConfig::Topology::kSentinel:
            if (config_.master_service.empty()) throw StoreError("Sentinel mode needs the master service name");
            if (config_.sentinels.empty()) throw StoreError("Sentinel mode needs at least one sentinel");
            break;
        case RedisConfig::Topology::kCluster: {
            if (config_.cluster_nodes.empty()) throw StoreError("Cluster mode needs at least one node");
            const std::string tag =
                config_.key_hash_tag && !config_.key_hash_tag->empty() ? *config_.key_hash_tag : kDefaultKeyHashTag;
            ValidateHashTag(tag);
            prefix_ = tag + prefix_;
            break;
        }
    }
    if (tls) {
#ifdef SPLIT_REDIS_TLS
        const RedisConfig::Tls t = config_.tls.value_or(RedisConfig::Tls{});
        if (t.server_name && t.server_name->empty()) throw StoreError("Redis TLS server_name must not be empty");
        if (!t.insecure && !RedisTlsVerifiesIdentity()) {
            throw StoreError(
                "Redis TLS certificate verification needs hiredis 1.5 or newer (redisSSLOptions::verify_name); this "
                "hiredis would accept any certificate from a trusted CA. Upgrade hiredis or set tls.insecure");
        }
        static std::once_flag init;
        std::call_once(init, [] { redisInitOpenSSL(); });
        tls_ = std::make_unique<Tls>();
        tls_->config = t;
        // Fail fast on bad files or names for the endpoints known now.
        switch (config_.topology) {
            case RedisConfig::Topology::kSingle:
            case RedisConfig::Topology::kUrl: tls_->context(host_); break;
            case RedisConfig::Topology::kSentinel:
                for (const auto& node : config_.sentinels) tls_->context(node.first);
                break;
            case RedisConfig::Topology::kCluster:
                for (const auto& node : config_.cluster_nodes) tls_->context(node.first);
                break;
        }
#else
        throw StoreError("Redis TLS needs an SDK built with SPLIT_REDIS_TLS (hiredis_ssl and OpenSSL)");
#endif
    }
}

RedisBackend::~RedisBackend() = default;

std::string RedisBackend::key(const std::string& k) const { return prefix_.empty() ? k : prefix_ + "." + k; }

namespace {

RedisReply Command(redisContext* c, const RedisCommand& args) {
    std::vector<const char*> argv;
    std::vector<size_t> lens;
    for (const auto& a : args) {
        argv.push_back(a.data());
        lens.push_back(a.size());
    }
    auto* r = static_cast<redisReply*>(redisCommandArgv(c, static_cast<int>(argv.size()), argv.data(), lens.data()));
    if (r == nullptr) throw StoreError(c->err ? std::string(c->errstr) : "no reply");
    RedisReply out = CopyReply(r);
    freeReplyObject(r);
    return out;
}

}  // namespace

std::unique_ptr<RedisBackend::Conn> RedisBackend::ConnectTo(const std::string& host, int port) {
    auto conn = std::make_unique<Conn>();
    conn->c = redisConnectWithTimeout(host.c_str(), port, ToTimeval(config_.connect_timeout));
    const std::string where = host + ":" + std::to_string(port);
    if (!conn->Ok()) throw StoreError("could not connect to Redis at " + where + ": " + conn->Error());
    redisSetTimeout(conn->c, ToTimeval(config_.socket_timeout));
#ifdef SPLIT_REDIS_TLS
    if (tls_ && redisInitiateSSLWithContext(conn->c, tls_->context(host)) != REDIS_OK) {
        throw StoreError("Redis TLS handshake with " + where + " failed: " + conn->Error());
    }
#endif
    return conn;
}

std::unique_ptr<RedisBackend::Conn> RedisBackend::Open() {
    std::unique_ptr<Conn> conn;
    switch (config_.topology) {
        case RedisConfig::Topology::kSingle:
        case RedisConfig::Topology::kUrl: conn = ConnectTo(host_, port_); break;
        case RedisConfig::Topology::kSentinel: {
            std::string last = "no sentinel answered";
            for (const auto& [host, port] : config_.sentinels) {
                try {
                    auto s = ConnectTo(host, port);
                    const auto r = Command(s->c, {"SENTINEL", "get-master-addr-by-name", config_.master_service});
                    if (r.type != RedisReply::Type::kArray || r.elements.size() < 2) {
                        last = "sentinel " + host + " does not know master " + config_.master_service;
                        continue;
                    }
                    conn = ConnectTo(r.elements[0].str, ParsePort(r.elements[1].str));
                    break;
                } catch (const StoreError& e) {
                    last = e.what();
                }
            }
            if (!conn) throw StoreError(last);
            break;
        }
        case RedisConfig::Topology::kCluster: {
            std::optional<std::pair<std::string, int>> owner;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                owner = owner_;
            }
            std::string last = "no cluster node answered";
            if (owner) {
                try {
                    conn = ConnectTo(owner->first, owner->second);
                } catch (const StoreError& e) {
                    last = e.what();
                }
            }
            for (std::size_t i = 0; !conn && i < config_.cluster_nodes.size(); ++i) {
                try {
                    conn = ConnectTo(config_.cluster_nodes[i].first, config_.cluster_nodes[i].second);
                } catch (const StoreError& e) {
                    last = e.what();
                }
            }
            if (!conn) throw StoreError(last);
            break;
        }
    }
    Prepare(*conn);
    return conn;
}

void RedisBackend::Prepare(Conn& conn) {
    const auto username = config_.username ? config_.username : url_username_;
    const auto password = config_.password ? config_.password : url_password_;
    if (password) {
        RedisCommand auth{"AUTH"};
        if (username) auth.push_back(*username);
        auth.push_back(*password);
        const auto r = Command(conn.c, auth);
        if (r.type == RedisReply::Type::kError) throw StoreError("Redis AUTH failed: " + r.str);
    }
    const int db = config_.db != 0 ? config_.db : url_db_;
    if (db != 0 && config_.topology != RedisConfig::Topology::kCluster) {
        const auto r = Command(conn.c, {"SELECT", std::to_string(db)});
        if (r.type == RedisReply::Type::kError) throw StoreError("Redis SELECT failed: " + r.str);
    }
}

std::unique_ptr<RedisBackend::Conn> RedisBackend::Pooled() {
    std::lock_guard<std::mutex> lock(mutex_);
    while (!idle_.empty()) {
        auto conn = std::move(idle_.back());
        idle_.pop_back();
        if (conn->Ok() && !ClosedWhileIdle(conn->c, tls_ != nullptr)) return conn;
    }
    return nullptr;
}

void RedisBackend::PutBack(std::unique_ptr<Conn> conn) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (conn->Ok() && idle_.size() < config_.max_connections) idle_.push_back(std::move(conn));
}

std::vector<RedisReply> RedisBackend::Pipeline(const std::vector<RedisCommand>& commands, bool retry) {
    const unsigned attempts = retry ? 1 + config_.max_retries : 1;
    std::string last = "no connection attempt was made";
    int redirects = 0;
    // Cluster: the node an ASK reply named, which serves the next request after ASKING.
    std::optional<std::pair<std::string, int>> ask;
    const bool transaction = !commands.empty() && commands.front() == RedisCommand{"MULTI"};
    const RedisCommand asking{"ASKING"};
    for (unsigned attempt = 0; attempt < attempts;) {
        std::unique_ptr<Conn> conn = attempt == 0 && redirects == 0 ? Pooled() : nullptr;
        const bool asked = ask.has_value();
        try {
            if (asked) {
                conn = ConnectTo(ask->first, ask->second);
                Prepare(*conn);
            } else if (!conn) {
                conn = Open();
            }
        } catch (const StoreError& e) {
            last = e.what();
            logger_.Debug("Redis connection attempt " + std::to_string(attempt + 1) + " failed: " + last);
            ask.reset();
            ++attempt;
            continue;
        }
        ask.reset();
        // ASKING covers the next command, or a whole MULTI transaction.
        std::vector<const RedisCommand*> sent;
        for (const auto& args : commands) {
            if (asked && (!transaction || sent.empty())) sent.push_back(&asking);
            sent.push_back(&args);
        }
        bool failed = false;
        for (const auto* args : sent) {
            std::vector<const char*> argv;
            std::vector<size_t> lens;
            for (const auto& a : *args) {
                argv.push_back(a.data());
                lens.push_back(a.size());
            }
            if (redisAppendCommandArgv(conn->c, static_cast<int>(argv.size()), argv.data(), lens.data()) != REDIS_OK) {
                failed = true;
                break;
            }
        }
        // Appending only buffers; reading the replies sends the commands.
        const bool may_have_run = !failed;
        std::vector<RedisReply> replies;
        for (std::size_t i = 0; !failed && i < sent.size(); ++i) {
            void* raw = nullptr;
            if (redisGetReply(conn->c, &raw) != REDIS_OK || raw == nullptr) {
                failed = true;
                break;
            }
            if (sent[i] != &asking) replies.push_back(CopyReply(static_cast<redisReply*>(raw)));
            freeReplyObject(raw);
        }
        if (failed) {
            last = conn->Error();
            {
                std::lock_guard<std::mutex> lock(mutex_);
                idle_.clear();
            }
            if (may_have_run && !retry) {
                throw UncertainWriteError("Redis connection failed after the commands were sent: " + last);
            }
            logger_.Debug("Redis command attempt " + std::to_string(attempt + 1) + " failed (" + last +
                          "); reconnecting");
            ++attempt;
            continue;
        }
        if (std::any_of(replies.begin(), replies.end(), Readonly)) {
            // A replica, such as a demoted Sentinel master: forget it so the master is looked up again.
            logger_.Warning(
                "Redis answered READONLY: the server is a replica (a failover may have happened); the "
                "connections are dropped so the next command finds the master");
            std::lock_guard<std::mutex> lock(mutex_);
            idle_.clear();
            return replies;
        }
        std::optional<std::pair<std::string, int>> moved;
        if (config_.topology == RedisConfig::Topology::kCluster && redirects < kMaxRedirects) {
            for (const auto& r : replies) {
                if ((moved = Redirection(r, "MOVED ")) || (ask = Redirection(r, "ASK "))) break;
            }
        }
        if (moved || ask) {
            // The commands did not run (a transaction is discarded); send them where the slot is.
            ++redirects;
            logger_.Debug(std::string("Redis cluster redirected the command (") + (moved ? "MOVED" : "ASK") + " to " +
                          (moved ? moved->first + ":" + std::to_string(moved->second)
                                 : ask->first + ":" + std::to_string(ask->second)) +
                          ")");
            if (moved) {
                std::lock_guard<std::mutex> lock(mutex_);
                owner_ = moved;
                idle_.clear();
            } else if (!asked) {
                PutBack(std::move(conn));
            }
            continue;
        }
        if (!asked) PutBack(std::move(conn));
        return replies;
    }
    throw StoreError(last);
}

namespace {

void CheckReply(const RedisReply& r) {
    if (r.type == RedisReply::Type::kError) throw StoreError(r.str);
}

std::vector<RedisReply> AsArray(const RedisReply& r) {
    CheckReply(r);
    return r.elements;
}

}  // namespace

std::vector<std::optional<core::Flag>> RedisBackend::Flags(const std::vector<std::string>& names) {
    if (names.empty()) return {};
    RedisCommand mget{"MGET"};
    for (const auto& n : names) mget.push_back(key("SPLITIO.split." + n));
    std::vector<std::optional<core::Flag>> out;
    for (const auto& r : AsArray(Pipeline({mget}, true).at(0))) {
        out.push_back(r.type == RedisReply::Type::kString ? ParseStoredFlag(r.str, logger_) : std::nullopt);
    }
    out.resize(names.size());
    return out;
}

std::vector<std::optional<core::RuleBasedSegment>> RedisBackend::RuleBasedSegments(
    const std::vector<std::string>& names) {
    if (names.empty()) return {};
    RedisCommand mget{"MGET"};
    for (const auto& n : names) mget.push_back(key("SPLITIO.rbsegment." + n));
    std::vector<std::optional<core::RuleBasedSegment>> out;
    for (const auto& r : AsArray(Pipeline({mget}, true).at(0))) {
        out.push_back(r.type == RedisReply::Type::kString ? ParseStoredRuleBasedSegment(r.str, logger_) : std::nullopt);
    }
    out.resize(names.size());
    return out;
}

std::vector<bool> RedisBackend::SegmentMemberships(const std::vector<std::string>& segments, const std::string& k) {
    if (segments.empty()) return {};
    std::vector<RedisCommand> cmds;
    for (const auto& s : segments) cmds.push_back({"SISMEMBER", key("SPLITIO.segment." + s), k});
    std::vector<bool> out;
    for (const auto& r : Pipeline(cmds, true)) {
        CheckReply(r);
        out.push_back(r.integer != 0);
    }
    return out;
}

std::vector<std::string> RedisBackend::FlagSetMembers(const std::vector<std::string>& sets) {
    if (sets.empty()) return {};
    std::vector<RedisCommand> cmds;
    for (const auto& s : sets) cmds.push_back({"SMEMBERS", key("SPLITIO.flagSet." + s)});
    std::vector<std::string> out;
    for (const auto& r : Pipeline(cmds, true)) {
        for (const auto& m : AsArray(r)) out.push_back(m.str);
    }
    return out;
}

std::int64_t RedisBackend::TrafficTypeCount(const std::string& traffic_type) {
    const auto r = Pipeline({{"GET", key("SPLITIO.trafficType." + traffic_type)}}, true).at(0);
    CheckReply(r);
    if (r.type != RedisReply::Type::kString) return 0;
    const std::string text(core::PyStrip(r.str));
    char* end = nullptr;
    const long long v = std::strtoll(text.c_str(), &end, 10);
    return !text.empty() && end == text.c_str() + text.size() ? v : 0;
}

std::vector<std::string> RedisBackend::FlagNames() {
    const std::string prefix = key("SPLITIO.split.");
    if (config_.topology == RedisConfig::Topology::kCluster) {
        // All keys share the cluster hash tag. Resolve its owner before KEYS, which is not redirected itself.
        Pipeline({{"EXISTS", prefix}}, true);
    }
    std::vector<std::string> out;
    for (const auto& r : AsArray(Pipeline({{"KEYS", prefix + "*"}}, true).at(0))) {
        if (r.str.rfind(prefix, 0) == 0) out.push_back(r.str.substr(prefix.size()));
    }
    return out;
}

void RedisBackend::Ping() {
    const auto r = Pipeline({{"PING"}}, false).at(0);
    CheckReply(r);
}

void RedisBackend::write(const std::vector<Write>& writes) {
    struct Check {
        std::size_t index;
        std::string key;
    };
    std::vector<RedisCommand> cmds{{"MULTI"}};
    std::vector<Check> checks;
    std::size_t n = 0;
    for (const auto& w : writes) {
        const char* list = nullptr;
        const char* hash = nullptr;
        switch (w.kind) {
            case Write::Kind::kImpressions: list = "SPLITIO.impressions"; break;
            case Write::Kind::kEvents: list = "SPLITIO.events"; break;
            case Write::Kind::kUniqueKeys: list = "SPLITIO.uniquekeys"; break;
            case Write::Kind::kImpressionCounts: hash = "SPLITIO.impressions.count"; break;
            case Write::Kind::kLatency: hash = "SPLITIO.telemetry.latencies"; break;
            case Write::Kind::kException: hash = "SPLITIO.telemetry.exceptions"; break;
            case Write::Kind::kInitConfig:
                cmds.push_back({"HSET", key("SPLITIO.telemetry.init"), w.field, w.value});
                ++n;
                continue;
        }
        if (list != nullptr) {
            if (w.items.empty()) continue;
            const std::string k = key(list);
            // Same as the hashes below: a key with no TTL gets one after EXEC. `EXPIRE ... NX` would do this in
            // the transaction, but Redis before 7.0 rejects it while queuing, which aborts the whole write.
            cmds.push_back({"TTL", k});
            checks.push_back({n, k});
            ++n;
            for (std::size_t i = 0; i < w.items.size(); i += kMaxPush) {
                RedisCommand push{"RPUSH", k};
                const auto end = std::min(w.items.size(), i + kMaxPush);
                push.insert(push.end(), w.items.begin() + static_cast<std::ptrdiff_t>(i),
                            w.items.begin() + static_cast<std::ptrdiff_t>(end));
                cmds.push_back(std::move(push));
                ++n;
            }
            continue;
        }
        std::vector<std::pair<std::string, std::int64_t>> fields = w.counts;
        if (w.kind != Write::Kind::kImpressionCounts) fields = {{w.field, 1}};
        if (fields.empty()) continue;
        const std::string k = key(hash);
        cmds.push_back({"TTL", k});
        checks.push_back({n, k});
        ++n;
        for (const auto& [field, by] : fields) {
            cmds.push_back({"HINCRBY", k, field, std::to_string(by)});
            ++n;
        }
    }
    if (n == 0) return;
    cmds.push_back({"EXEC"});
    const auto replies = Pipeline(cmds, false);
    // An error before EXEC discards the transaction (EXECABORT).
    for (const auto& r : replies) {
        if (r.type == RedisReply::Type::kError) throw StoreError(r.str);
    }
    const RedisReply& exec = replies.back();
    if (exec.type != RedisReply::Type::kArray) throw StoreError("Redis transaction was not executed");
    if (exec.elements.size() != n) throw UncertainWriteError("Redis transaction returned an unexpected reply");
    // The other commands of an executed transaction ran.
    for (const auto& r : exec.elements) {
        if (r.type == RedisReply::Type::kError) throw UncertainWriteError(r.str);
    }
    std::vector<RedisCommand> expire;
    std::vector<std::string> keys;
    for (const auto& c : checks) {
        const RedisReply& r = exec.elements[c.index];
        if (r.type != RedisReply::Type::kInteger) continue;
        const bool created = r.integer < 0;
        if (created && std::find(keys.begin(), keys.end(), c.key) == keys.end()) {
            keys.push_back(c.key);
            expire.push_back({"EXPIRE", c.key, std::to_string(kKeyTtlSeconds)});
        }
    }
    if (expire.empty()) return;
    try {
        // A refused command (NOPERM, READONLY, ...) comes back as an error reply, not an exception, and would
        // otherwise leave the key without a TTL.
        const auto expire_replies = Pipeline(expire, true);
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (i >= expire_replies.size()) {
                logger_.Warning("Could not set the TTL of " + keys[i] + ": no reply from Redis");
            } else if (expire_replies[i].type == RedisReply::Type::kError) {
                logger_.Warning("Could not set the TTL of " + keys[i] + ": " + expire_replies[i].str);
            }
        }
    } catch (const StoreError& e) {
        std::string list;
        for (const auto& k : keys) list += (list.empty() ? "" : ", ") + k;
        logger_.Warning("Could not set the TTL of " + list + ": " + e.what());
    }
}

}  // namespace split::runtime
