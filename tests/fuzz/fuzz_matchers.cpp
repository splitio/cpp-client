// libFuzzer target: the matcher building blocks that take text from a flag definition (regex patterns,
// semantic versions) and from the application (the text they are matched against).
//
// The input is split at the first NUL into two strings, A and B.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "core/error.hpp"
#include "core/regex.hpp"
#include "core/semver.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view all(reinterpret_cast<const char*>(data), size);
    const auto split_at = all.find('\0');
    const std::string_view a = all.substr(0, split_at);
    const std::string_view b = split_at == std::string_view::npos ? std::string_view() : all.substr(split_at + 1);

    const auto left = split::core::Semver::Parse(a);
    const auto right = split::core::Semver::Parse(b);
    if (left && right) {
        // Comparison must be antisymmetric and consistent with equality.
        const int forward = left->Compare(*right);
        const int backward = right->Compare(*left);
        if (forward != -backward) __builtin_trap();
    }
    try {
        const split::core::CompiledRegex regex{std::string(a)};
        regex.IsMatch(b);
    } catch (const split::core::ParseError&) {
    }
    return 0;
}
