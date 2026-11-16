// libFuzzer target: flag and rule-based-segment definitions, whether they come from the service, from
// a stored cache entry, or from a localhost file (JSON, YAML, legacy `.split`, segment files).
//
// The first input byte picks the parser, the rest is the text.
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "core/error.hpp"
#include "core/model.hpp"
#include "server_side/localhost_file.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) return 0;
    const std::string_view text(reinterpret_cast<const char*>(data) + 1, size - 1);
    try {
        switch (data[0] % 6) {
            case 0: split::core::Flag::Parse(text); break;
            case 1: split::core::RuleBasedSegment::Parse(text); break;
            case 2: split::core::ParseJsonDefinitions(text, 1700000000); break;
            case 3: split::core::ParseYamlDefinitions(text); break;
            case 4: split::core::ParseLegacyDefinitions(text); break;
            default: split::core::ParseSegmentFile(text); break;
        }
    } catch (const split::core::ParseError&) {
    }
    return 0;
}
