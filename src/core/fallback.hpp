#ifndef SPLIT_CORE_FALLBACK_HPP_
#define SPLIT_CORE_FALLBACK_HPP_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace split::core {

inline constexpr const char* kFallbackTreatmentRegex = "^[0-9]+[.a-zA-Z0-9_-]*$|^[a-zA-Z]+[a-zA-Z0-9_-]*$";
inline constexpr std::size_t kFallbackTreatmentSize = 100;

struct FallbackTreatment {
    std::string treatment;
    std::optional<std::string> config;

    friend bool operator==(const FallbackTreatment& a, const FallbackTreatment& b) {
        return a.treatment == b.treatment && a.config == b.config;
    }
};

// Treatment, config and label for a control result.
using Resolved = std::tuple<std::string, std::optional<std::string>, std::optional<std::string>>;

// Fallback treatments that replace control results, globally or per flag
// (models/fallback_config.py, client/config.py).
struct FallbackTreatmentsConfig {
    std::optional<FallbackTreatment> global;
    std::unordered_map<std::string, FallbackTreatment> by_flag;

    // Drops invalid entries the way the Python config sanitizer does and returns the warnings
    // to log.
    std::pair<FallbackTreatmentsConfig, std::vector<std::string>> sanitized() const;

    Resolved Resolve(std::string_view flag, const std::optional<std::string>& label) const;
};

// Python re.match of the fallback treatment regex ($ also matches before a final newline).
bool MatchesTreatmentRegex(std::string_view name) noexcept;

}  // namespace split::core

#endif
