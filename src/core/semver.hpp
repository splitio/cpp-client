#ifndef SPLIT_CORE_SEMVER_HPP_
#define SPLIT_CORE_SEMVER_HPP_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace split::core {

// Semantic versions as the Python SDK parses and compares them
// (models/grammar/matchers/utils/utils.py).
class Semver {
public:
    // nullopt when `version` is not a valid semantic version.
    static std::optional<Semver> Parse(std::string_view version);

    // Normalized version string used for equality and list membership.
    const std::string& version() const noexcept { return version_; }

    // Python Semver.compare: build metadata only matters for exact equality. Returns -1, 0 or 1.
    int Compare(const Semver& other) const;

private:
    std::string major_;
    std::string minor_;
    std::string patch_;
    std::vector<std::string> pre_release_;
    bool is_stable_ = true;
    std::string version_;
};

}  // namespace split::core

#endif
