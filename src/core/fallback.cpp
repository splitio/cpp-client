#include "core/fallback.hpp"

#include <algorithm>

#include "core/labels.hpp"
#include "core/unicode.hpp"

namespace split::core {

namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool IsWord(char c) { return IsDigit(c) || IsAlpha(c) || c == '_' || c == '-'; }

std::size_t CodePoints(std::string_view text) {
    std::size_t n = 0;
    std::size_t i = 0;
    while (i < text.size()) {
        NextCodePoint(text, i);
        ++n;
    }
    return n;
}

bool Validate(const FallbackTreatment& fallback, std::vector<std::string>& warnings) {
    if (!MatchesTreatmentRegex(fallback.treatment)) {
        warnings.push_back(std::string("Config: Fallback treatment should match regex ") + kFallbackTreatmentRegex);
        return false;
    }
    if (CodePoints(fallback.treatment) > kFallbackTreatmentSize) {
        warnings.push_back("Config: Fallback treatment size should not exceed " +
                           std::to_string(kFallbackTreatmentSize) + " characters");
        return false;
    }
    return true;
}

}  // namespace

bool MatchesTreatmentRegex(std::string_view name) noexcept {
    if (!name.empty() && name.back() == '\n') {
        name.remove_suffix(1);
    }
    if (name.empty()) {
        return false;
    }
    if (IsDigit(name.front())) {
        return std::all_of(name.begin(), name.end(), [](char c) { return IsWord(c) || c == '.'; });
    }
    if (IsAlpha(name.front())) {
        return std::all_of(name.begin(), name.end(), IsWord);
    }
    return false;
}

std::pair<FallbackTreatmentsConfig, std::vector<std::string>> FallbackTreatmentsConfig::sanitized() const {
    std::vector<std::string> warnings;
    FallbackTreatmentsConfig out;
    if (global) {
        if (Validate(*global, warnings)) {
            out.global = global;
        } else {
            warnings.emplace_back("Config: global fallbacktreatment parameter is discarded.");
        }
    }
    std::vector<std::string> names;
    names.reserve(by_flag.size());
    for (const auto& entry : by_flag) {
        names.push_back(entry.first);
    }
    std::sort(names.begin(), names.end());
    for (const auto& name : names) {
        const auto& fallback = by_flag.at(name);
        if (MatchesTreatmentRegex(name) && Validate(fallback, warnings)) {
            out.by_flag.emplace(name, fallback);
        } else {
            warnings.push_back("Config: fallback treatment parameter for feature flag " + name + " is discarded.");
        }
    }
    return {std::move(out), std::move(warnings)};
}

Resolved FallbackTreatmentsConfig::Resolve(std::string_view flag, const std::optional<std::string>& label) const {
    const FallbackTreatment* chosen = nullptr;
    const auto it = by_flag.find(std::string(flag));
    if (it != by_flag.end()) {
        chosen = &it->second;
    } else if (global) {
        chosen = &*global;
    }
    if (chosen == nullptr) {
        return {labels::kControl, std::nullopt, label};
    }
    std::optional<std::string> prefixed;
    if (label) {
        prefixed = std::string(labels::kFallbackPrefix) + *label;
    }
    return {chosen->treatment, chosen->config, std::move(prefixed)};
}

}  // namespace split::core
