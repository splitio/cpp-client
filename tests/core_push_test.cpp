#include <limits>
#include <string>

#include <zlib.h>

#include "check.hpp"
#include "core/push.hpp"

using namespace split::core;

namespace {

std::string Encode64(const std::string& data) {
    static const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (std::size_t i = 0; i < data.size(); i += 3) {
        const std::size_t len = std::min<std::size_t>(3, data.size() - i);
        std::uint32_t n = static_cast<unsigned char>(data[i]) << 16;
        if (len > 1) n |= static_cast<unsigned char>(data[i + 1]) << 8;
        if (len > 2) n |= static_cast<unsigned char>(data[i + 2]);
        for (std::size_t j = 0; j < 4; ++j) out.push_back(j <= len ? a[(n >> (18 - 6 * j)) & 63] : '=');
    }
    return out;
}

std::string DeflateWith(const std::string& data, int window) {
    z_stream zs{};
    deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, window, 8, Z_DEFAULT_STRATEGY);
    std::string out(deflateBound(&zs, static_cast<uLong>(data.size())) + 32, '\0');
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
    zs.avail_in = static_cast<uInt>(data.size());
    zs.next_out = reinterpret_cast<Bytef*>(&out[0]);
    zs.avail_out = static_cast<uInt>(out.size());
    deflate(&zs, Z_FINISH);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return out;
}

template <typename F>
bool ThrowsParseError(F f) {
    try {
        f();
    } catch (const ParseError&) {
        return true;
    }
    return false;
}

}  // namespace

SPLIT_TEST(push_decodes_sse_stream_lines) {
    SseDecoder d;
    CHECK(!d.PushLine(":keepalive"));
    CHECK(!d.PushLine("id: 1"));
    CHECK(!d.PushLine("event: message"));
    CHECK(!d.PushLine("data: {\"a\":1}"));
    CHECK(!d.PushLine("data:second"));
    const auto event = d.PushLine("\r");
    CHECK(event.has_value());
    if (event) {
        CHECK(event->id == std::optional<std::string>("1"));
        CHECK(event->event == std::optional<std::string>("message"));
        CHECK(event->data == std::optional<std::string>("{\"a\":1}\nsecond"));
    }
    CHECK(!d.PushLine(""));
}

SPLIT_TEST(push_rejects_unterminated_multiline_events_and_resets) {
    SseDecoder d;
    const std::string line = "data:" + std::string(1024 * 1024 - 6, 'x');
    for (std::size_t i = 0; i < 32; ++i) CHECK(!d.PushLine(line));
    CHECK(ThrowsParseError([&] { d.PushLine("data:overflow"); }));
    CHECK(!d.PushLine("data:ok"));
    const auto event = d.PushLine("");
    CHECK(event && event->data == std::optional<std::string>("ok"));
}

SPLIT_TEST(push_event_size_budget_resets_between_events) {
    SseDecoder d;
    const std::string line = "data:" + std::string(1024 * 1024 - 6, 'x');
    for (int event = 0; event < 2; ++event) {
        for (int i = 0; i < 20; ++i) CHECK(!d.PushLine(line));
        CHECK(d.PushLine("").has_value());
    }
}

SPLIT_TEST(push_parses_auth_token) {
    const std::string jwt =
        "eyJhbGciOiJIUzI1NiJ9."
        "eyJ4LWFibHktY2FwYWJpbGl0eSI6ICJ7XCJ4eHh4X3h4eHhfc3BsaXRzXCI6IFtcInN1YnNjcmliZVwiXSwgXCJ4eHh4X3h4eHhfc2VnbWVudH"
        "NcIjogW1wic3Vic2NyaWJlXCJdLCBcImNvbnRyb2xfcHJpXCI6IFtcInN1YnNjcmliZVwiLCBcImNoYW5uZWwtbWV0YWRhdGE6cHVibGlzaGVy"
        "c1wiXSwgXCJjb250cm9sX3NlY1wiOiBbXCJzdWJzY3JpYmVcIiwgXCJjaGFubmVsLW1ldGFkYXRhOnB1Ymxpc2hlcnNcIl19IiwgImV4cCI6ID"
        "E3"
        "MDAwMDM2MDAsICJpYXQiOiAxNzAwMDAwMDAwfQ.sig";
    const Token t = Token::FromAuthResponse("{\"pushEnabled\": true, \"token\": \"" + jwt + "\"}");
    CHECK(t.push_enabled);
    CHECK(t.exp == 1700003600 && t.iat == 1700000000 && t.RefreshInSecs(600) == 3000);
    CHECK_EQ(t.ChannelsParam(),
             "xxxx_xxxx_segments,xxxx_xxxx_splits,[?occupancy=metrics.publishers]control_pri,"
             "[?occupancy=metrics.publishers]control_sec");
    CHECK(!Token::FromAuthResponse("{\"pushEnabled\": false, \"token\": \"a.b.c\"}").push_enabled);
    CHECK(!Token::FromAuthResponse("{\"token\": \"a.b.c\"}").push_enabled);
    CHECK(!Token::FromAuthResponse("{\"pushEnabled\": true, \"token\": \"nodots\"}").push_enabled);
    CHECK(ThrowsParseError([] { Token::FromAuthResponse("{\"pushEnabled\": true, \"token\": \"a.!!.c\"}"); }));
}

SPLIT_TEST(push_tracks_status) {
    PushStatusTracker t;
    CHECK(!t.HandleOccupancy("control_pri", 1, 0));
    CHECK(t.HandleOccupancy("control_sec", 2, 0) == PushStatus::kDown);
    CHECK(!t.HandleOccupancy("control_sec", 1, 3));
    CHECK(t.HandleOccupancy("control_pri", 3, 1) == PushStatus::kUp);
    CHECK(t.HandleControl(ControlType::kStreamingPaused, 4) == PushStatus::kDown);
    CHECK(t.HandleControl(ControlType::kStreamingDisabled, 5) == PushStatus::kNonRetryableError);
    t.Reset();
    CHECK(t.HandleAblyError(AblyError{40142, 401, std::nullopt, std::nullopt}) == PushStatus::kRetryableError);
    CHECK(!t.HandleDisconnect());
    t.Reset();
    CHECK(t.HandleDisconnect() == PushStatus::kRetryableError);
}

SPLIT_TEST(push_token_lifetimes_cannot_overflow) {
    Token t;
    t.exp = std::numeric_limits<std::int64_t>::max();
    t.iat = std::numeric_limits<std::int64_t>::min();
    CHECK_EQ(t.RefreshInSecs(600), std::numeric_limits<std::int64_t>::max());
    t.exp = 30;
    t.iat = 0;
    CHECK_EQ(t.RefreshInSecs(600), 0);
    const Json claims{{"x-ably-capability", "{}"}, {"exp", std::numeric_limits<std::int64_t>::max()}, {"iat", 0}};
    const Json response{{"pushEnabled", true}, {"token", "e30." + Encode64(claims.dump()) + ".sig"}};
    CHECK(ThrowsParseError([&] { Token::FromAuthResponse(response.dump()); }));
}

SPLIT_TEST(push_base64_is_strict) {
    CHECK_EQ(Base64Decode("aGk=", false), "hi");
    CHECK_EQ(Base64Decode("aGk", true), "hi");
    CHECK_EQ(Base64Decode("-_8", true), std::string("\xfb\xff", 2));
    CHECK(ThrowsParseError([] { Base64Decode("aGk", false); }));
    CHECK(ThrowsParseError([] { Base64Decode("a=Gk", false); }));
    CHECK(ThrowsParseError([] { Base64Decode("aGl=", false); }));
    CHECK(ThrowsParseError([] { Base64Decode("a", true); }));
}

SPLIT_TEST(push_payloads_accept_padded_and_unpadded_base64) {
    // "{\"a\":1}" is 7 bytes: its base64 ends in two pad characters.
    CHECK_EQ(DecodePayload("eyJhIjoxfQ==", Compression::kNone).dump(), "{\"a\":1}");
    CHECK_EQ(DecodePayload("eyJhIjoxfQ", Compression::kNone).dump(), "{\"a\":1}");
    // "{\"a\":12}" is 8 bytes: its base64 ends in a single pad.
    CHECK_EQ(DecodePayload("eyJhIjoxMn0=", Compression::kNone).dump(), "{\"a\":12}");
    CHECK_EQ(DecodePayload("eyJhIjoxMn0", Compression::kNone).dump(), "{\"a\":12}");
    CHECK(ThrowsParseError([] { DecodePayload("a", Compression::kNone); }));
}

SPLIT_TEST(push_payloads_decompress_and_are_capped) {
    const std::string json = "{\"name\":\"f\",\"n\":[1,2,3]}";
    CHECK_EQ(DecodePayload(Encode64(json), Compression::kNone).dump(), Json::parse(json).dump());
    CHECK_EQ(DecodePayload(" " + Encode64(DeflateWith(json, 15 + 16)) + "\n", Compression::kGzip).dump(),
             Json::parse(json).dump());
    CHECK_EQ(DecodePayload(Encode64(DeflateWith(json, 15)), Compression::kZlib).dump(), Json::parse(json).dump());
    CHECK(ThrowsParseError([&] { DecodePayload(Encode64(DeflateWith(json, 15)), Compression::kGzip); }));
    const std::string truncated = DeflateWith(json, 15 + 16);
    CHECK(ThrowsParseError(
        [&] { DecodePayload(Encode64(truncated.substr(0, truncated.size() / 2)), Compression::kGzip); }));
    CHECK(ThrowsParseError([&] { DecodePayload(Encode64("not json"), Compression::kNone); }));

    // A small payload that inflates past the cap is rejected instead of filling memory.
    const std::string bomb = DeflateWith(std::string(kMaxPayloadBytes + 1024, ' '), 15);
    CHECK(bomb.size() < 100 * 1024);
    CHECK(ThrowsParseError([&] { DecodePayload(Encode64(bomb), Compression::kZlib); }));
}
