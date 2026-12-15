// libFuzzer target: the parsers for what the service sends over HTTP (flag, segment and membership
// bodies). A ParseError is the documented way to reject bad input; anything else escaping, a crash,
// a sanitizer report or a hang is a finding.
//
// The first input byte picks the parser, the rest is the body.
#include <cstddef>
#include <cstdint>
#include <string>

#include "core/error.hpp"
#include "runtime/api.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) return 0;
    const std::string body(reinterpret_cast<const char*>(data) + 1, size - 1);
    try {
        switch (data[0] % 4) {
            case 0: split::runtime::ParseSplitChanges(body); break;
            case 1: split::runtime::ParseSplitChangesV11(body); break;
            case 2: split::runtime::ParseSegmentChanges(body); break;
            default: split::runtime::ParseMemberships(body); break;
        }
    } catch (const split::core::ParseError&) {
    }
    return 0;
}
