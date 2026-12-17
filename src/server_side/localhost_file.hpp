#ifndef SPLIT_SERVER_SIDE_LOCALHOST_FILE_HPP_
#define SPLIT_SERVER_SIDE_LOCALHOST_FILE_HPP_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/evaluator.hpp"
#include "core/json.hpp"
#include "core/model.hpp"

namespace split::core {

// Localhost file formats (Python `LocalSplitSynchronizerBase`, `LocalSegmentSynchronizerBase`).
// Every format is turned into `splitChanges`-shaped JSON that the regular flag parser reads.

enum class FlagFormat { kJson, kYaml, kLegacy };

// `.json` selects JSON, `.yaml`/`.yml` YAML, anything else the legacy format.
FlagFormat FormatFromPath(std::string_view path);

// One `ff` or `rbs` section after sanitizing.
struct DefinitionSection {
    std::int64_t till = -1;
    std::vector<Json> items;
};

struct JsonDefinitions {
    DefinitionSection flags;
    DefinitionSection rule_based_segments;
};

// A segment file after sanitizing.
struct SegmentFile {
    std::string name;
    std::int64_t till = -1;
    std::vector<std::string> added;
    std::vector<std::string> removed;
};

// Parses a JSON flag file. `now_secs` fills seeds that are missing or zero. Throws ParseError.
JsonDefinitions ParseJsonDefinitions(std::string_view text, std::int64_t now_secs);

// Parses a YAML flag file. Throws ParseError. Flags come out sorted by name.
std::vector<Json> ParseYamlDefinitions(std::string_view text);

// Parses a legacy `.split` file. Invalid lines are dropped. Flags come out sorted by name.
std::vector<Json> ParseLegacyDefinitions(std::string_view text);

// Parses a segment file. Throws ParseError when the name is missing or blank.
SegmentFile ParseSegmentFile(std::string_view text);

// In-memory definitions for localhost mode. Reads never block; updates are copy-on-write.
class LocalhostStore : public EvaluationData {
public:
    explicit LocalhostStore(std::unordered_set<std::string> flag_sets_filter = {});

    const Flag* flag(std::string_view name) const override;
    const RuleBasedSegment* rule_based_segment(std::string_view name) const override;
    bool SegmentContains(std::string_view segment, std::string_view key) const override;

    std::int64_t FlagChangeNumber() const;
    std::int64_t RuleBasedSegmentChangeNumber() const;
    // nullopt when the segment was never stored.
    std::optional<std::int64_t> SegmentChangeNumber(std::string_view name) const;

    // Standard segments referenced by the stored flags and rule-based segments.
    std::unordered_set<std::string> ReferencedSegmentNames() const;

    // Applies a `splitChanges` page: active flags that pass the flag sets filter are stored, all
    // others removed. Returns the standard segments the stored flags reference.
    std::unordered_set<std::string> UpdateFlags(std::vector<Flag> flags, std::int64_t till);

    // Replaces every flag without the flag sets filter (legacy and YAML files).
    void ReplaceFlags(std::vector<Flag> flags, std::int64_t till);

    // Applies the `rbs` part of a page. Returns the referenced standard segments.
    std::unordered_set<std::string> UpdateRuleBasedSegments(std::vector<RuleBasedSegment> segments, std::int64_t till);

    void PutSegment(std::string name, std::vector<std::string> keys, std::int64_t till);

    // Adds and removes keys of a known segment.
    void UpdateSegment(std::string_view name, const std::vector<std::string>& added,
                       const std::vector<std::string>& removed, std::int64_t till);

private:
    struct Segment {
        StringSet keys;
        std::int64_t change_number = -1;
    };
    struct State {
        std::unordered_map<std::string, Flag> flags;
        std::unordered_map<std::string, RuleBasedSegment> rule_based_segments;
        std::unordered_map<std::string, Segment> segments;
        std::int64_t flag_change_number = -1;
        std::int64_t rbs_change_number = -1;
    };

    const State& state() const { return *state_; }

    std::unordered_set<std::string> filter_;
    std::shared_ptr<const State> state_;
};

// Applies parsed JSON definitions unless they are older than what is stored. Returns the
// standard segments the applied definitions reference and that are not stored yet.
std::unordered_set<std::string> ApplyJson(LocalhostStore& store, const JsonDefinitions& defs);

// Replaces every stored flag with the parsed YAML or legacy definitions.
void ApplyStatic(LocalhostStore& store, const std::vector<Json>& raw);

}  // namespace split::core

#endif
