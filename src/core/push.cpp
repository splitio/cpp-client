#include "core/push.hpp"

#include <array>
#include <limits>

#include <zlib.h>

#include "core/hash.hpp"

namespace split::core {

namespace {

constexpr const char* kTagOccupancy = "[meta]occupancy";

Json ParseJson(std::string_view text) {
    Json out = Json::parse(text.begin(), text.end(), nullptr, false);
    if (out.is_discarded()) throw ParseError("event parsing error: Error parsing json");
    return out;
}

ParseError Error(const std::string& message) { return ParseError("event parsing error: " + message); }

// serde_json `AsI64`: integers that fit, nothing else.
std::optional<std::int64_t> AsI64(const Json& data, const char* name) {
    if (!data.is_object()) return std::nullopt;
    const auto it = data.find(name);
    if (it == data.end()) return std::nullopt;
    if (it->is_number_unsigned()) {
        const auto v = it->get<std::uint64_t>();
        if (v > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) return std::nullopt;
        return static_cast<std::int64_t>(v);
    }
    if (it->is_number_integer()) return it->get<std::int64_t>();
    return std::nullopt;
}

std::optional<std::string> AsStr(const Json& data, const char* name) {
    if (!data.is_object()) return std::nullopt;
    const auto it = data.find(name);
    if (it == data.end() || !it->is_string()) return std::nullopt;
    return it->get<std::string>();
}

std::string FieldStr(const Json& data, const char* name) {
    auto v = AsStr(data, name);
    if (!v) throw Error(std::string("missing field ") + name);
    return std::move(*v);
}

std::string InflateAll(const std::string& raw, Compression compression) {
    z_stream zs{};
    const int window = compression == Compression::kGzip ? 15 + 16 : 15;
    if (inflateInit2(&zs, window) != Z_OK) throw Error("decompression failed: init");
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(raw.data()));
    zs.avail_in = static_cast<uInt>(raw.size());
    std::string out;
    std::array<char, 16384> buf{};
    int rc = Z_OK;
    while (rc != Z_STREAM_END) {
        zs.next_out = reinterpret_cast<Bytef*>(buf.data());
        zs.avail_out = static_cast<uInt>(buf.size());
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) {
            inflateEnd(&zs);
            throw Error("decompression failed: " + std::string(zs.msg ? zs.msg : "corrupt data"));
        }
        out.append(buf.data(), buf.size() - zs.avail_out);
        if (out.size() > kMaxPayloadBytes) {
            inflateEnd(&zs);
            throw Error("decompression failed: payload larger than " + std::to_string(kMaxPayloadBytes) + " bytes");
        }
        if (rc == Z_OK && zs.avail_in == 0 && zs.avail_out != 0) {
            inflateEnd(&zs);
            throw Error("decompression failed: unexpected end of data");
        }
    }
    inflateEnd(&zs);
    return out;
}

int Base64Value(char c, bool url) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == (url ? '-' : '+')) return 62;
    if (c == (url ? '_' : '/')) return 63;
    return -1;
}

std::string_view Trim(std::string_view s) {
    const auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; };
    while (!s.empty() && ws(s.front())) s.remove_prefix(1);
    while (!s.empty() && ws(s.back())) s.remove_suffix(1);
    return s;
}

}  // namespace

std::optional<ControlType> ParseControlType(std::string_view raw) {
    if (raw == "STREAMING_ENABLED" || raw == "STREAMING_RESUMED") return ControlType::kStreamingEnabled;
    if (raw == "STREAMING_PAUSED") return ControlType::kStreamingPaused;
    if (raw == "STREAMING_DISABLED") return ControlType::kStreamingDisabled;
    return std::nullopt;
}

const char* ControlTypeName(ControlType type) noexcept {
    switch (type) {
        case ControlType::kStreamingEnabled: return "STREAMING_ENABLED";
        case ControlType::kStreamingPaused: return "STREAMING_PAUSED";
        case ControlType::kStreamingDisabled: return "STREAMING_DISABLED";
    }
    return "";
}

std::optional<Compression> CompressionFromCode(std::int64_t code) {
    switch (code) {
        case 0: return Compression::kNone;
        case 1: return Compression::kGzip;
        case 2: return Compression::kZlib;
        default: return std::nullopt;
    }
}

std::string Base64Decode(std::string_view text, bool url_safe_no_pad) {
    std::size_t len = text.size();
    if (!url_safe_no_pad) {
        if (len % 4 != 0) throw Error("invalid base64: invalid length");
        std::size_t pad = 0;
        while (pad < 2 && len > 0 && text[len - 1] == '=') {
            --len;
            ++pad;
        }
    } else if (len % 4 == 1) {
        throw Error("invalid base64: invalid length");
    }
    std::string out;
    out.reserve(len * 3 / 4);
    std::uint32_t acc = 0;
    int bits = 0;
    for (std::size_t i = 0; i < len; ++i) {
        const int v = Base64Value(text[i], url_safe_no_pad);
        if (v < 0) throw Error("invalid base64: invalid byte at offset " + std::to_string(i));
        acc = (acc << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFF));
        }
    }
    if (bits > 0 && (acc & ((1u << bits) - 1)) != 0) throw Error("invalid base64: invalid last symbol");
    return out;
}

namespace {

// A push payload is standard base64, with or without the trailing padding (the Dart SDK accepts both).
std::string DecodePushBase64(std::string_view text) {
    std::string padded(Trim(text));
    if (padded.size() % 4 == 2)
        padded += "==";
    else if (padded.size() % 4 == 3)
        padded += "=";
    return Base64Decode(padded, false);
}

}  // namespace

Json DecodePayload(std::string_view data, Compression compression) {
    std::string raw = DecodePushBase64(data);
    if (compression != Compression::kNone) raw = InflateAll(raw, compression);
    if (raw.size() > kMaxPayloadBytes)
        throw Error("payload larger than " + std::to_string(kMaxPayloadBytes) + " bytes");
    Json out = Json::parse(raw, nullptr, false);
    if (out.is_discarded()) throw Error("invalid definition json");
    return out;
}

std::optional<Json> DefinitionUpdate::DecodeDefinition() const {
    if (!compression || !definition) return std::nullopt;
    const auto c = CompressionFromCode(*compression);
    if (!c) throw Error("unknown compression " + std::to_string(*compression));
    return DecodePayload(*definition, *c);
}

bool DefinitionUpdate::IsInstantUpdate(std::optional<std::int64_t> storage_change_number) const {
    return compression.has_value() && previous_change_number == storage_change_number;
}

MembershipStrategy MembershipUpdate::kind() const noexcept {
    switch (strategy) {
        case 1: return MembershipStrategy::kBoundedFetch;
        case 2: return MembershipStrategy::kKeyList;
        case 3: return MembershipStrategy::kSegmentRemoval;
        default: return MembershipStrategy::kUnboundedFetch;
    }
}

std::uint64_t MembershipKeyHash(std::string_view key) noexcept { return Murmur3128X64(key, 0); }

std::string DecodeBitmap(std::string_view data, Compression compression) {
    std::string raw = DecodePushBase64(data);
    if (compression != Compression::kNone) raw = InflateAll(raw, compression);
    if (raw.size() > kMaxPayloadBytes)
        throw Error("payload larger than " + std::to_string(kMaxPayloadBytes) + " bytes");
    return raw;
}

bool BitmapContains(const std::string& bitmap, std::uint64_t key_hash) noexcept {
    if (bitmap.empty()) return false;
    const std::uint64_t bits = static_cast<std::uint64_t>(bitmap.size()) * 8;
    const std::uint64_t index = static_cast<std::uint32_t>(key_hash) % bits;
    return (static_cast<unsigned char>(bitmap[index / 8]) & (1u << (index % 8))) != 0;
}

namespace {

void ReadHashes(const Json& object, const char* name, std::set<std::uint64_t>& into) {
    const auto it = object.find(name);
    if (it == object.end() || it->is_null()) return;
    if (!it->is_array()) throw Error(std::string("key list field ") + name + " is not an array");
    for (const auto& item : *it) {
        if (item.is_number_unsigned()) {
            into.insert(item.get<std::uint64_t>());
        } else if (item.is_string()) {
            const auto& text = item.get_ref<const std::string&>();
            if (text.empty() || text.size() > 20 || text.find_first_not_of("0123456789") != std::string::npos) {
                throw Error("invalid key hash");
            }
            try {
                into.insert(std::stoull(text));
            } catch (const std::exception&) {
                throw Error("invalid key hash");
            }
        } else {
            throw Error("invalid key hash");
        }
    }
}

}  // namespace

KeyList DecodeKeyList(std::string_view data, Compression compression) {
    const Json doc = DecodePayload(data, compression);
    if (!doc.is_object()) throw Error("key list is not an object");
    KeyList list;
    ReadHashes(doc, "a", list.added);
    ReadHashes(doc, "r", list.removed);
    return list;
}

std::chrono::milliseconds MembershipDelay(const MembershipUpdate& update, std::string_view key) noexcept {
    if (update.hash_function == std::optional<std::int64_t>(0)) return std::chrono::milliseconds(0);
    std::int64_t interval = update.interval_ms.value_or(0);
    if (interval <= 0) interval = 60'000;
    const std::uint32_t h = Murmur332(key, update.seed.value_or(0));
    return std::chrono::milliseconds(static_cast<std::int64_t>(h % static_cast<std::uint64_t>(interval)));
}

bool AblyError::ShouldBeIgnored() const noexcept { return !code || *code < 40000 || *code > 49999; }

bool AblyError::IsRetryable() const noexcept { return code && *code >= 40140 && *code <= 40149; }

namespace {

Notification ParseUpdate(std::string channel, std::optional<std::int64_t> timestamp, const Json& data,
                         const std::string& kind) {
    const auto change_number = AsI64(data, "changeNumber");
    const auto definition = [&](std::int64_t cn) {
        return DefinitionUpdate{channel, timestamp, cn, AsI64(data, "pcn"), AsStr(data, "d"), AsI64(data, "c")};
    };
    if (kind == "SPLIT_UPDATE" && change_number) return SplitUpdate{definition(*change_number)};
    if (kind == "RB_SEGMENT_UPDATE" && change_number) return RuleBasedSegmentUpdate{definition(*change_number)};
    if (kind == "SPLIT_KILL" && change_number) {
        auto name = FieldStr(data, "splitName");
        auto treatment = FieldStr(data, "defaultTreatment");
        return SplitKill{std::move(channel), timestamp, *change_number, std::move(name), std::move(treatment)};
    }
    if (kind == "MEMBERSHIPS_MS_UPDATE" || kind == "MEMBERSHIPS_LS_UPDATE") {
        const auto cn = AsI64(data, "cn");
        if (!cn) throw Error("missing field cn");
        MembershipUpdate update;
        update.channel = std::move(channel);
        update.timestamp = timestamp;
        update.large = kind == "MEMBERSHIPS_LS_UPDATE";
        update.change_number = *cn;
        if (data.contains("n") && data.at("n").is_array()) {
            for (const auto& name : data.at("n")) {
                if (name.is_string()) update.names.push_back(name.get<std::string>());
            }
        }
        update.compression = AsI64(data, "c");
        update.data = AsStr(data, "d");
        update.strategy = AsI64(data, "u").value_or(0);
        update.interval_ms = AsI64(data, "i");
        update.hash_function = AsI64(data, "h");
        update.seed = AsI64(data, "s");
        return update;
    }
    if (kind == "SEGMENT_UPDATE") {
        auto name = FieldStr(data, "segmentName");
        return SegmentUpdate{std::move(channel), timestamp, change_number, std::move(name)};
    }
    throw Error("unrecognized event type " + kind);
}

std::optional<Notification> ParseMessage(const Json& data) {
    if (!data.is_object() || !data.contains("data") || !data.contains("channel")) return std::nullopt;
    const Json& channel_value = data.at("channel");
    std::string channel = channel_value.is_string() ? channel_value.get<std::string>() : std::string();
    const auto timestamp = AsI64(data, "timestamp");
    const Json& inner = data.at("data");
    if (!inner.is_string()) throw Error("message data is not a string");
    const Json parsed = ParseJson(inner.get_ref<const std::string&>());
    if (AsStr(data, "name") == std::optional<std::string>(kTagOccupancy)) {
        const Json* metrics = parsed.is_object() && parsed.contains("metrics") ? &parsed.at("metrics") : nullptr;
        const auto publishers = metrics ? AsI64(*metrics, "publishers") : std::nullopt;
        if (!publishers) throw Error("missing occupancy publishers");
        for (auto pos = channel.find(kOccupancyPrefix); pos != std::string::npos;
             pos = channel.find(kOccupancyPrefix)) {
            channel.erase(pos, std::char_traits<char>::length(kOccupancyPrefix));
        }
        return Occupancy{std::move(channel), timestamp, *publishers};
    }
    const std::string kind = FieldStr(parsed, "type");
    if (kind == "CONTROL") {
        const std::string raw = FieldStr(parsed, "controlType");
        const auto type = ParseControlType(raw);
        if (!type) throw Error("unknown control type " + raw);
        return Control{std::move(channel), timestamp, *type};
    }
    return ParseUpdate(std::move(channel), timestamp, parsed, kind);
}

}  // namespace

std::optional<Notification> ParseIncomingEvent(std::string_view event, std::string_view data) {
    const Json parsed = ParseJson(data);
    if (event == kSseEventMessage) return ParseMessage(parsed);
    if (event == kSseEventError) {
        return AblyError{AsI64(parsed, "code"), AsI64(parsed, "statusCode"), AsStr(parsed, "message"),
                         AsStr(parsed, "href")};
    }
    throw Error("unknown event type " + std::string(event));
}

Token Token::FromAuthResponse(std::string_view body) {
    const Json raw = ParseJson(body);
    const Json* enabled = raw.is_object() && raw.contains("pushEnabled") ? &raw.at("pushEnabled") : nullptr;
    const auto token = AsStr(raw, "token");
    if (!enabled || !enabled->is_boolean() || !token) return Token{};
    std::string_view trimmed = Trim(*token);
    std::vector<std::string_view> parts;
    for (std::size_t start = 0;;) {
        const auto dot = trimmed.find('.', start);
        parts.push_back(trimmed.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start));
        if (dot == std::string_view::npos) break;
        start = dot + 1;
    }
    if (!enabled->get<bool>() || parts.size() < 2) return Token{};
    std::string_view payload = parts[1];
    while (!payload.empty() && payload.back() == '=') payload.remove_suffix(1);
    std::string decoded;
    try {
        decoded = Base64Decode(payload, true);
    } catch (const ParseError&) {
        std::string standard(payload);
        while (standard.size() % 4 != 0) standard.push_back('=');
        decoded = Base64Decode(standard, false);
    }
    const Json claims = Json::parse(decoded, nullptr, false);
    if (claims.is_discarded()) throw Error("invalid token claims");
    const auto capability = AsStr(claims, "x-ably-capability");
    if (!capability) throw Error("missing x-ably-capability");
    const Json caps = Json::parse(*capability, nullptr, false);
    if (caps.is_discarded() || !caps.is_object()) throw Error("invalid x-ably-capability");
    Token out;
    for (const auto& [name, list] : caps.items()) {
        if (!list.is_array()) throw Error("invalid x-ably-capability");
        std::vector<std::string> values;
        for (const auto& v : list) {
            if (!v.is_string()) throw Error("invalid x-ably-capability");
            values.push_back(v.get<std::string>());
        }
        out.channels.emplace(name, std::move(values));
    }
    const auto exp = AsI64(claims, "exp");
    if (!exp) throw Error("missing exp");
    const auto iat = AsI64(claims, "iat");
    if (!iat) throw Error("missing iat");
    if (*iat < 0 || *exp <= *iat || *exp > std::numeric_limits<std::int64_t>::max() / 1000) {
        throw Error("invalid token lifetime");
    }
    out.push_enabled = true;
    out.token = *token;
    out.exp = *exp;
    out.iat = *iat;
    return out;
}

std::int64_t Token::RefreshInSecs(std::int64_t grace_secs) const noexcept {
    if (exp <= iat) return 0;
    const auto lifetime = static_cast<std::uint64_t>(exp) - static_cast<std::uint64_t>(iat);
    const auto grace = static_cast<std::uint64_t>(std::max<std::int64_t>(0, grace_secs));
    if (lifetime <= grace) return 0;
    return static_cast<std::int64_t>(
        std::min(lifetime - grace, static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())));
}

std::string Token::ChannelsParam() const {
    std::string out;
    const auto add = [&](const std::string& s) { out += (out.empty() ? "" : ",") + s; };
    for (const auto& [name, caps] : channels) {
        if (caps.size() == 1 && caps[0] == "subscribe") add(name);
    }
    for (const auto& [name, caps] : channels) {
        for (const auto& c : caps) {
            if (c == "channel-metadata:publishers") {
                add(kOccupancyPrefix + name);
                break;
            }
        }
    }
    return out;
}

std::optional<SseEvent> SseDecoder::PushLine(std::string_view line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.remove_suffix(1);
    if (line.empty()) {
        event_bytes_ = 0;
        if (!has_fields_) return std::nullopt;
        has_fields_ = false;
        SseEvent out = std::move(current_);
        current_ = SseEvent{};
        return out;
    }
    if (line.front() == ':') return std::nullopt;
    if (line.size() >= kMaxSseEventBytes - event_bytes_) {
        current_ = SseEvent{};
        has_fields_ = false;
        event_bytes_ = 0;
        throw Error("SSE event exceeds size limit");
    }
    event_bytes_ += line.size() + 1;
    std::string_view field = line;
    std::string_view value;
    if (const auto colon = line.find(':'); colon != std::string_view::npos) {
        field = line.substr(0, colon);
        value = line.substr(colon + 1);
        if (!value.empty() && value.front() == ' ') value.remove_prefix(1);
    }
    if (field == "id") {
        current_.id = std::string(value);
    } else if (field == "event") {
        current_.event = std::string(value);
    } else if (field == "retry") {
        current_.retry = std::string(value);
    } else if (field == "data") {
        if (current_.data) {
            *current_.data += "\n";
            *current_.data += value;
        } else {
            current_.data = std::string(value);
        }
    } else {
        return std::nullopt;
    }
    has_fields_ = true;
    return std::nullopt;
}

void PushStatusTracker::Reset() {
    publishers_["control_pri"] = 2;
    publishers_["control_sec"] = 2;
    last_control_ = ControlType::kStreamingEnabled;
    last_status_ = PushStatus::kUp;
    control_ts_ = -1;
    occupancy_ts_ = -1;
    shutdown_expected_ = false;
}

std::optional<PushStatus> PushStatusTracker::Propagate(PushStatus status) {
    last_status_ = status;
    return status;
}

bool PushStatusTracker::OccupancyOk() const {
    for (const auto& [_, count] : publishers_) {
        if (count > 0) return true;
    }
    return false;
}

std::optional<PushStatus> PushStatusTracker::UpdateStatus() {
    if (last_status_ == PushStatus::kUp) {
        if (!OccupancyOk() || last_control_ == ControlType::kStreamingPaused) return Propagate(PushStatus::kDown);
        if (last_control_ == ControlType::kStreamingDisabled) return Propagate(PushStatus::kNonRetryableError);
    } else if (last_status_ == PushStatus::kDown) {
        if (OccupancyOk() && last_control_ == ControlType::kStreamingEnabled) return Propagate(PushStatus::kUp);
        if (last_control_ == ControlType::kStreamingDisabled) return Propagate(PushStatus::kNonRetryableError);
    }
    return std::nullopt;
}

std::optional<PushStatus> PushStatusTracker::HandleOccupancy(const std::string& channel, std::int64_t timestamp,
                                                             std::int64_t publishers) {
    if (shutdown_expected_ || publishers_.count(channel) == 0 || occupancy_ts_ > timestamp) return std::nullopt;
    occupancy_ts_ = timestamp;
    publishers_[channel] = publishers;
    return UpdateStatus();
}

std::optional<PushStatus> PushStatusTracker::HandleControl(ControlType type, std::int64_t timestamp) {
    if (shutdown_expected_ || control_ts_ > timestamp) return std::nullopt;
    control_ts_ = timestamp;
    last_control_ = type;
    return UpdateStatus();
}

std::optional<PushStatus> PushStatusTracker::HandleAblyError(const AblyError& e) {
    if (shutdown_expected_ || e.ShouldBeIgnored()) return std::nullopt;
    NotifySseShutdownExpected();
    return Propagate(e.IsRetryable() ? PushStatus::kRetryableError : PushStatus::kNonRetryableError);
}

std::optional<PushStatus> PushStatusTracker::HandleDisconnect() {
    if (shutdown_expected_) return std::nullopt;
    return Propagate(PushStatus::kRetryableError);
}

}  // namespace split::core
