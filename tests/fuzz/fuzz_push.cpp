// libFuzzer target: streaming (SSE) input. The service, or anyone who can reach the connection, controls
// these bytes: event parsing, base64, and the compressed payloads of instant updates.
//
// The first byte picks the entry point, the rest is split at the first NUL into two strings
// (event and data for an SSE event, a compression code and the payload otherwise).
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "core/error.hpp"
#include "core/push.hpp"

namespace {

using split::core::Compression;

Compression CompressionFor(std::uint8_t selector) {
    switch (selector % 3) {
        case 0: return Compression::kNone;
        case 1: return Compression::kGzip;
        default: return Compression::kZlib;
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size < 2) return 0;
    const std::uint8_t selector = data[0];
    const std::string rest(reinterpret_cast<const char*>(data) + 1, size - 1);
    const auto split_at = rest.find('\0');
    const std::string first = rest.substr(0, split_at);
    const std::string second = split_at == std::string::npos ? std::string() : rest.substr(split_at + 1);
    try {
        switch (selector % 6) {
            case 0: split::core::ParseIncomingEvent(first, second); break;
            case 1: split::core::Base64Decode(rest, false); break;
            case 2: split::core::Base64Decode(rest, true); break;
            case 3: split::core::DecodePayload(rest, CompressionFor(selector >> 3)); break;
            case 4: split::core::DecodeBitmap(rest, CompressionFor(selector >> 3)); break;
            default: split::core::DecodeKeyList(rest, CompressionFor(selector >> 3)); break;
        }
    } catch (const split::core::ParseError&) {
    }
    return 0;
}
