#include "core/semver.hpp"

#include <algorithm>

#include "core/pycompat.hpp"
#include "core/unicode.hpp"

namespace split::core {

namespace {

bool IsAsciiNumeric(std::string_view part) {
    if (part.empty()) {
        return false;
    }
    for (char c : part) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

// Python part.isnumeric(): true for a non-empty part whose characters are all numeric.
bool IsPyNumeric(std::string_view part) {
    if (part.empty()) {
        return false;
    }
    std::size_t i = 0;
    while (i < part.size()) {
        if (!IsNumeric(NextCodePoint(part, i))) {
            return false;
        }
    }
    return true;
}

std::optional<std::string> Component(std::string_view text) {
    auto parsed = ParseIntDigits(text);
    if (!parsed || parsed->first) {
        return std::nullopt;
    }
    return std::move(parsed->second);
}

std::vector<std::string_view> Split(std::string_view text, char sep) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t idx = text.find(sep, start);
        if (idx == std::string_view::npos) {
            parts.push_back(text.substr(start));
            return parts;
        }
        parts.push_back(text.substr(start, idx - start));
        start = idx + 1;
    }
}

}  // namespace

std::optional<Semver> Semver::Parse(std::string_view version) {
    std::string_view without_metadata = version;
    std::optional<std::string_view> metadata;
    const std::size_t plus = version.find('+');
    if (plus != std::string_view::npos) {
        if (plus + 1 == version.size()) {
            return std::nullopt;
        }
        without_metadata = version.substr(0, plus);
        metadata = version.substr(plus + 1);
    }
    Semver out;
    std::string_view core = without_metadata;
    const std::size_t dash = without_metadata.find('-');
    if (dash != std::string_view::npos) {
        const std::string_view data = without_metadata.substr(dash + 1);
        if (data.empty()) {
            return std::nullopt;
        }
        for (std::string_view part : Split(data, '.')) {
            if (IsPyNumeric(part)) {
                // str(int(part)): a Unicode decimal digit reads as its value, any other numeric
                // character makes int() raise and the version invalid.
                auto c = Component(part);
                if (!c) {
                    return std::nullopt;
                }
                out.pre_release_.push_back(std::move(*c));
            } else {
                out.pre_release_.emplace_back(part);
            }
        }
        core = without_metadata.substr(0, dash);
    }
    const auto parts = Split(core, '.');
    if (parts.size() != 3) {
        return std::nullopt;
    }
    auto major = Component(parts[0]);
    auto minor = Component(parts[1]);
    auto patch = Component(parts[2]);
    if (!major || !minor || !patch) {
        return std::nullopt;
    }
    out.major_ = std::move(*major);
    out.minor_ = std::move(*minor);
    out.patch_ = std::move(*patch);
    out.version_ = out.major_ + "." + out.minor_ + "." + out.patch_;
    if (!out.pre_release_.empty()) {
        out.version_ += '-';
        for (std::size_t i = 0; i < out.pre_release_.size(); ++i) {
            if (i > 0) {
                out.version_ += '.';
            }
            out.version_ += out.pre_release_[i];
        }
    }
    if (metadata) {
        out.version_ += '+';
        out.version_.append(metadata->data(), metadata->size());
    }
    out.is_stable_ = out.pre_release_.empty();
    return out;
}

int Semver::Compare(const Semver& other) const {
    if (version_ == other.version_) {
        return 0;
    }
    int c = CmpDigits(major_, other.major_);
    if (c == 0) {
        c = CmpDigits(minor_, other.minor_);
    }
    if (c == 0) {
        c = CmpDigits(patch_, other.patch_);
    }
    if (c != 0) {
        return c;
    }
    if (!is_stable_ && other.is_stable_) {
        return -1;
    }
    if (is_stable_ && !other.is_stable_) {
        return 1;
    }
    const std::size_t n = std::min(pre_release_.size(), other.pre_release_.size());
    for (std::size_t i = 0; i < n; ++i) {
        const std::string& a = pre_release_[i];
        const std::string& b = other.pre_release_[i];
        if (a == b) {
            continue;
        }
        if (IsAsciiNumeric(a) && IsAsciiNumeric(b)) {
            return CmpDigits(a, b);
        }
        return a < b ? -1 : 1;
    }
    if (pre_release_.size() == other.pre_release_.size()) {
        return 0;
    }
    return pre_release_.size() < other.pre_release_.size() ? -1 : 1;
}

}  // namespace split::core
