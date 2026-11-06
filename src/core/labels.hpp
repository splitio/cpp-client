#ifndef SPLIT_CORE_LABELS_HPP_
#define SPLIT_CORE_LABELS_HPP_

// Treatment and impression label strings shared by every SDK (models/impressions.py).
namespace split::core::labels {

inline constexpr const char* kControl = "control";

inline constexpr const char* kKilled = "killed";
inline constexpr const char* kNoConditionMatched = "default rule";
inline constexpr const char* kSplitNotFound = "definition not found";
inline constexpr const char* kNotInSplit = "not in split";
inline constexpr const char* kException = "exception";
inline constexpr const char* kNotReady = "not ready";
inline constexpr const char* kPrerequisitesNotMet = "prerequisites not met";
inline constexpr const char* kUnsupportedMatcher = "targeting rule type unsupported by sdk";

// Prefix added to the label when a fallback treatment replaces control.
inline constexpr const char* kFallbackPrefix = "fallback - ";

}  // namespace split::core::labels

#endif
