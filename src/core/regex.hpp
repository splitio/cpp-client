#ifndef SPLIT_CORE_REGEX_HPP_
#define SPLIT_CORE_REGEX_HPP_

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace split::core {

// MATCHES_STRING patterns, compiled once with PCRE2. Matching is an unanchored search like
// Python's re.search. Backtracking is bounded: a match that runs past the limits does not match.
class CompiledRegex {
public:
    // Steps the matcher may take before giving up, the same bound Rust gives fancy-regex.
    static constexpr std::uint32_t kMatchLimit = 100000;
    // Nested backtracking frames, and the heap they may use, per match.
    static constexpr std::uint32_t kDepthLimit = 10000;
    static constexpr std::uint32_t kHeapLimitKib = 20 * 1024;

    // Throws ParseError for a pattern that does not compile or that this SDK rejects.
    explicit CompiledRegex(std::string_view pattern);

    struct MatchResult {
        bool matched = false;
        // Zero for a match or ordinary non-match; otherwise the negative PCRE2 return code.
        int error = 0;
    };

    MatchResult Match(std::string_view text) const noexcept;
    bool IsMatch(std::string_view text) const noexcept;

    const std::string& pattern() const noexcept { return pattern_; }

private:
    struct Impl;
    std::string pattern_;
    std::shared_ptr<const Impl> impl_;
};

}  // namespace split::core

#endif
