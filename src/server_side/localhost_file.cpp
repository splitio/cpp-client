#include "server_side/localhost_file.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <utility>
#include <variant>

#include "core/error.hpp"
#include "core/input.hpp"
#include "core/pycompat.hpp"
#include "core/validation.hpp"

namespace split::core {

namespace {

bool WordChar(unsigned char c) { return std::isalnum(c) != 0 || c == '_' || c == '-'; }

// A legacy line is `flag treatment`, where both words are letters, digits, `_` or `-`.
std::optional<std::pair<std::string, std::string>> LegacyDefinition(std::string_view line) {
    if (!line.empty() && line.back() == '\n') line.remove_suffix(1);
    std::size_t feature_end = 0;
    while (feature_end < line.size() && WordChar(static_cast<unsigned char>(line[feature_end]))) ++feature_end;
    if (feature_end == 0 || feature_end == line.size()) return std::nullopt;
    std::size_t treatment_start = feature_end;
    while (treatment_start < line.size() && std::isspace(static_cast<unsigned char>(line[treatment_start])) != 0) {
        ++treatment_start;
    }
    if (treatment_start == feature_end || treatment_start == line.size()) return std::nullopt;
    for (std::size_t i = treatment_start; i < line.size(); ++i) {
        if (!WordChar(static_cast<unsigned char>(line[i]))) return std::nullopt;
    }
    return std::make_pair(std::string(line.substr(0, feature_end)), std::string(line.substr(treatment_start)));
}

Json MakeCondition(Json matcher, const std::string& treatment) {
    return Json{{"partitions", Json::array({Json{{"treatment", treatment}, {"size", 100}}})},
                {"conditionType", "WHITELIST"},
                {"label", "some_other_label"},
                {"matcherGroup", Json{{"matchers", Json::array({std::move(matcher)})}, {"combiner", "AND"}}}};
}

Json AllKeysCondition(const std::string& treatment) {
    return MakeCondition(Json{{"matcherType", "ALL_KEYS"}, {"negate", false}}, treatment);
}

Json WhitelistCondition(std::vector<std::string> keys, const std::string& treatment) {
    return MakeCondition(
        Json{{"matcherType", "WHITELIST"}, {"negate", false}, {"whitelistMatcherData", Json{{"whitelist", keys}}}},
        treatment);
}

// `_make_feature_flag`.
Json MakeFlag(const std::string& name, Json conditions, std::optional<Json> configs) {
    Json flag{{"changeNumber", 123},
              {"trafficTypeName", "user"},
              {"name", name},
              {"trafficAllocation", 100},
              {"trafficAllocationSeed", 123456},
              {"seed", 321654},
              {"status", "ACTIVE"},
              {"killed", false},
              {"defaultTreatment", "control"},
              {"algo", 2},
              {"conditions", std::move(conditions)},
              {"prerequisites", Json::array()}};
    if (configs) flag["configurations"] = std::move(*configs);
    return flag;
}

// Text of a YAML scalar. nullopt for null, collections, and anchors.
std::optional<std::string> YamlScalar(const Json& node) {
    if (node.is_string()) return node.get<std::string>();
    if (node.is_number_integer()) return std::to_string(node.get<std::int64_t>());
    if (node.is_number_float()) return node.dump();
    if (node.is_boolean()) return node.get<bool>() ? "true" : "false";
    return std::nullopt;
}

}  // namespace

FlagFormat FormatFromPath(std::string_view path) {
    std::string name(path);
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name.size() >= 5 && name.compare(name.size() - 5, 5, ".json") == 0) return FlagFormat::kJson;
    if (name.size() >= 5 && name.compare(name.size() - 5, 5, ".yaml") == 0) return FlagFormat::kYaml;
    if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".yml") == 0) return FlagFormat::kYaml;
    return FlagFormat::kLegacy;
}

std::vector<Json> ParseLegacyDefinitions(std::string_view text) {
    std::string normalized(text);
    for (std::size_t i = 0; i + 1 < normalized.size();) {
        if (normalized[i] == '\r' && normalized[i + 1] == '\n') {
            normalized.replace(i, 2, "\n");
        } else {
            ++i;
        }
    }
    std::replace(normalized.begin(), normalized.end(), '\r', '\n');
    // A repeated flag keeps its last line; the map sorts the result by name.
    std::map<std::string, Json> flags;
    std::size_t start = 0;
    while (start <= normalized.size()) {
        const std::size_t end = normalized.find('\n', start);
        const std::string_view line(normalized.data() + start,
                                    (end == std::string::npos ? normalized.size() : end) - start);
        const bool blank = std::all_of(line.begin(), line.end(), [](unsigned char c) { return std::isspace(c) != 0; });
        if (!blank && (line.empty() || line.front() != '#')) {
            if (auto parsed = LegacyDefinition(line))
                flags[parsed->first] =
                    MakeFlag(parsed->first, Json::array({AllKeysCondition(parsed->second)}), std::nullopt);
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    std::vector<Json> out;
    out.reserve(flags.size());
    for (auto& entry : flags) out.push_back(std::move(entry.second));
    return out;
}

namespace {

Json ParseText(std::string_view text) {
    try {
        return Json::parse(text.begin(), text.end());
    } catch (const Json::exception& e) {
        throw ParseError(std::string("invalid JSON: ") + e.what());
    }
}

std::optional<std::int64_t> AsInt(const Json* v) {
    if (v == nullptr || v->is_null()) return std::nullopt;
    if (v->is_number_integer()) return v->get<std::int64_t>();
    if (v->is_number_float()) return TruncateToInt64(v->get<double>());
    return std::nullopt;
}

// Python truthiness, for the old `splits` key that selects the legacy JSON shape.
bool Truthy(const Json* v) {
    if (v == nullptr || v->is_null()) return false;
    if (v->is_boolean()) return v->get<bool>();
    if (v->is_number()) return v->get<double>() != 0.0;
    if (v->is_string()) return !v->get_ref<const std::string&>().empty();
    return !v->empty();
}

bool SameNumber(const Json& a, const Json& b) {
    return a.is_number() && b.is_number() && a.get<double>() == b.get<double>();
}

// A missing or null element, one outside the bounds, not in `allowed` or in `rejected`, is
// replaced by `fallback`. Non-numbers fail numeric bounds.
void Sanitize(Json& obj, const char* key, Json fallback, std::optional<double> lower, std::optional<double> upper,
              const std::vector<Json>& allowed, const std::vector<Json>& rejected) {
    const auto it = obj.find(key);
    const bool present = it != obj.end() && !it->is_null();
    bool invalid = !present;
    if (present) {
        if (lower || upper) {
            invalid =
                !it->is_number() || (lower && it->get<double>() < *lower) || (upper && it->get<double>() > *upper);
        }
        if (!allowed.empty() && std::none_of(allowed.begin(), allowed.end(),
                                             [&](const Json& x) { return x == *it || SameNumber(x, *it); })) {
            invalid = true;
        }
        if (std::any_of(rejected.begin(), rejected.end(),
                        [&](const Json& x) { return x == *it || SameNumber(x, *it); })) {
            invalid = true;
        }
    }
    if (invalid) obj[key] = std::move(fallback);
}

bool HasName(const Json& obj) {
    const auto it = obj.find("name");
    if (it == obj.end() || !it->is_string()) return false;
    const std::string& name = it->get_ref<const std::string&>();
    return std::any_of(name.begin(), name.end(), [](unsigned char c) { return std::isspace(c) == 0; });
}

// Appends a 100% "off" rule unless the last condition is an ALL_KEYS rollout.
void EnsureDefaultRule(Json& obj) {
    if (!obj.contains("conditions") || !obj["conditions"].is_array()) obj["conditions"] = Json::array();
    Json& conditions = obj["conditions"];
    bool has_default = false;
    if (!conditions.empty()) {
        const Json& last = conditions.back();
        const auto type = last.find("conditionType");
        const auto group = last.find("matcherGroup");
        if (type != last.end() && type->is_string() && type->get<std::string>() == "ROLLOUT" && group != last.end() &&
            group->is_object()) {
            const auto matchers = group->find("matchers");
            if (matchers != group->end() && matchers->is_array()) {
                has_default = std::any_of(matchers->begin(), matchers->end(), [](const Json& m) {
                    const auto t = m.find("matcherType");
                    return t != m.end() && t->is_string() && t->get<std::string>() == "ALL_KEYS";
                });
            }
        }
    }
    if (!has_default) {
        conditions.push_back(Json{
            {"conditionType", "ROLLOUT"},
            {"matcherGroup",
             Json{{"combiner", "AND"},
                  {"matchers", Json::array({Json{{"keySelector", Json{{"trafficType", "user"}, {"attribute", nullptr}}},
                                                 {"matcherType", "ALL_KEYS"},
                                                 {"negate", false}}})}}},
            {"partitions",
             Json::array({Json{{"treatment", "on"}, {"size", 0}}, Json{{"treatment", "off"}, {"size", 100}}})},
            {"label", "default rule"}});
    }
}

// Nameless flags are skipped.
std::optional<Json> SanitizeFlag(Json raw, std::int64_t now_secs) {
    if (!raw.is_object() || !HasName(raw)) return std::nullopt;
    const Json none = nullptr;
    Sanitize(raw, "trafficTypeName", Json("user"), std::nullopt, std::nullopt, {}, {});
    Sanitize(raw, "trafficAllocation", Json(100), 0.0, 100.0, {}, {});
    Sanitize(raw, "trafficAllocationSeed", Json(now_secs), std::nullopt, std::nullopt, {}, {Json(0)});
    Sanitize(raw, "seed", Json(now_secs), std::nullopt, std::nullopt, {}, {Json(0)});
    Sanitize(raw, "status", Json("ACTIVE"), std::nullopt, std::nullopt, {Json("ACTIVE"), Json("ARCHIVED")}, {});
    Sanitize(raw, "killed", Json(false), std::nullopt, std::nullopt, {}, {});
    Sanitize(raw, "defaultTreatment", Json("control"), std::nullopt, std::nullopt, {}, {Json(""), Json(" ")});
    Sanitize(raw, "changeNumber", Json(0), 0.0, std::nullopt, {}, {});
    Sanitize(raw, "algo", Json(2), 2.0, 2.0, {}, {});
    EnsureDefaultRule(raw);
    Logs logs;
    const Input sets = raw.contains("sets") ? Input::FromJson(raw["sets"]) : Input::List({});
    raw["sets"] = ValidateFlagSets(logs, sets, "Localhost Validator");
    if (!raw.contains("prerequisites")) raw["prerequisites"] = Json::array();
    return raw;
}

// Nameless segments are skipped. No default rule is appended, unlike the Python SDK.
std::optional<Json> SanitizeRuleBasedSegment(Json raw) {
    if (!raw.is_object() || !HasName(raw)) return std::nullopt;
    Sanitize(raw, "trafficTypeName", Json("user"), std::nullopt, std::nullopt, {}, {});
    Sanitize(raw, "status", Json("ACTIVE"), std::nullopt, std::nullopt, {Json("ACTIVE"), Json("ARCHIVED")}, {});
    Sanitize(raw, "changeNumber", Json(0), 0.0, std::nullopt, {}, {});
    if (!raw.contains("conditions") || !raw["conditions"].is_array()) raw["conditions"] = Json::array();
    return raw;
}

DefinitionSection SectionOf(const Json* raw) {
    DefinitionSection out;
    if (raw == nullptr || !raw->is_object()) return out;
    const auto till = raw->find("t");
    const auto parsed = AsInt(till == raw->end() ? nullptr : &*till);
    out.till = parsed && *parsed >= -1 ? *parsed : -1;
    const auto items = raw->find("d");
    if (items != raw->end() && items->is_array()) out.items.assign(items->begin(), items->end());
    return out;
}

}  // namespace

JsonDefinitions ParseJsonDefinitions(std::string_view text, std::int64_t now_secs) {
    Json root = ParseText(text);
    if (!root.is_object()) throw ParseError("the JSON root must be an object");
    const auto splits = root.find("splits");
    if (Truthy(splits == root.end() ? nullptr : &*splits)) {
        Json ff{{"d", root["splits"]}};
        if (root.contains("till")) ff["t"] = root["till"];
        root = Json{{"ff", std::move(ff)}};
    }
    JsonDefinitions defs;
    const auto ff = root.find("ff");
    const auto rbs = root.find("rbs");
    defs.flags = SectionOf(ff == root.end() ? nullptr : &*ff);
    defs.rule_based_segments = SectionOf(rbs == root.end() ? nullptr : &*rbs);
    std::vector<Json> flags;
    for (auto& item : defs.flags.items) {
        if (auto clean = SanitizeFlag(std::move(item), now_secs)) flags.push_back(std::move(*clean));
    }
    defs.flags.items = std::move(flags);
    std::vector<Json> segments;
    for (auto& item : defs.rule_based_segments.items) {
        if (auto clean = SanitizeRuleBasedSegment(std::move(item))) segments.push_back(std::move(*clean));
    }
    defs.rule_based_segments.items = std::move(segments);
    return defs;
}

SegmentFile ParseSegmentFile(std::string_view text) {
    const Json root = ParseText(text);
    if (!root.is_object()) throw ParseError("the JSON root must be an object");
    const auto name = root.find("name");
    if (name == root.end() || name->is_null()) throw ParseError("Segment does not have [name] element");
    if (!name->is_string() || !HasName(root)) throw ParseError("Segment [name] element is blank");
    SegmentFile out;
    out.name = name->get<std::string>();
    const auto till = root.find("till");
    const auto parsed = AsInt(till == root.end() ? nullptr : &*till);
    out.till = parsed && *parsed >= -1 && *parsed != 0 ? *parsed : -1;
    const auto strings = [&](const char* key) {
        std::vector<std::string> values;
        const auto it = root.find(key);
        if (it != root.end() && it->is_array()) {
            for (const auto& v : *it) {
                if (v.is_string()) values.push_back(v.get<std::string>());
            }
        }
        return values;
    };
    out.added = strings("added");
    out.removed = strings("removed");
    return out;
}

namespace {

// A minimal YAML reader for the localhost flag file: one document that is a list of
// `flag: {treatment, keys?, config?}` mappings. It covers the subset those files use.
class YamlReader {
public:
    explicit YamlReader(std::string_view text) : text_(text) {}

    Json Document() {
        SkipBom();
        Json doc = value(0);
        SkipSpaceAndComments();
        while (pos_ < text_.size() && (text_[pos_] == '\n' || text_[pos_] == '\r' || text_[pos_] == ' ')) ++pos_;
        if (pos_ != text_.size()) throw ParseError("expected a single YAML document");
        return doc;
    }

private:
    std::string_view text_;
    std::size_t pos_ = 0;

    [[noreturn]] void Fail(const char* what) const { throw ParseError(std::string("invalid YAML: ") + what); }

    void SkipBom() {
        if (text_.size() >= 3 && static_cast<unsigned char>(text_[0]) == 0xEF) pos_ = 3;
    }

    void SkipSpaceAndComments() {
        for (;;) {
            while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t')) ++pos_;
            if (pos_ < text_.size() && text_[pos_] == '#') {
                while (pos_ < text_.size() && text_[pos_] != '\n') ++pos_;
                continue;
            }
            break;
        }
    }

    // Moves to the next content line at `indent` or deeper. A shallower line is left for the
    // parent, so nested mappings do not look like a second document.
    bool NextLine(int indent) {
        const std::size_t saved = pos_;
        while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\r')) ++pos_;
        if (pos_ < text_.size() && text_[pos_] == '#') {
            while (pos_ < text_.size() && text_[pos_] != '\n') ++pos_;
        }
        if (pos_ == text_.size()) return false;
        if (text_[pos_] != '\n') {
            if (Column() < indent) {
                pos_ = saved;
                return false;
            }
            return true;
        }
        ++pos_;
        int spaces = 0;
        while (pos_ < text_.size() && text_[pos_] == ' ') {
            ++spaces;
            ++pos_;
        }
        if (pos_ < text_.size() && (text_[pos_] == '\n' || text_[pos_] == '#' || text_[pos_] == '\r')) {
            return NextLine(indent);
        }
        if (pos_ == text_.size() || spaces < indent) {
            pos_ = saved;
            return false;
        }
        return true;
    }

    void SkipBlankLines() {
        for (;;) {
            SkipSpaceAndComments();
            if (pos_ >= text_.size() || text_[pos_] != '\n') return;
            ++pos_;
        }
    }

    Json value(int indent) {
        SkipBlankLines();
        if (pos_ == text_.size()) Fail("unexpected end of file");
        if (text_[pos_] == '[') return FlowSequence();
        if (text_[pos_] == '{') return FlowMapping();
        if (text_[pos_] == '|' || text_[pos_] == '>') Fail("block scalars are not supported");
        if (text_[pos_] == '-' && BlockEntry()) return BlockSequence(indent);
        if (PlainKeyAhead()) return BlockMapping(indent);
        return Scalar();
    }

    bool BlockEntry() const {
        return pos_ + 1 < text_.size() &&
               (text_[pos_ + 1] == ' ' || text_[pos_ + 1] == '\n' || text_[pos_ + 1] == '\r');
    }

    bool PlainKeyAhead() const {
        // A quoted value is a scalar even when the quotes contain `: `.
        if (pos_ < text_.size() && (text_[pos_] == '"' || text_[pos_] == '\'')) return false;
        bool in_single = false;
        bool in_double = false;
        for (std::size_t i = pos_; i < text_.size() && text_[i] != '\n' && text_[i] != '#'; ++i) {
            const char c = text_[i];
            if (c == '\'' && !in_double)
                in_single = !in_single;
            else if (c == '"' && !in_single)
                in_double = !in_double;
            if (in_single || in_double) continue;
            if (c == ':' && (i + 1 == text_.size() || text_[i + 1] == ' ' || text_[i + 1] == '\n' ||
                             text_[i + 1] == '\r' || text_[i + 1] == '#')) {
                return true;
            }
        }
        return false;
    }

    Json BlockSequence(int /*indent*/) {
        Json out = Json::array();
        const int item_indent = Column();
        while (pos_ < text_.size() && text_[pos_] == '-' && BlockEntry() && Column() == item_indent) {
            ++pos_;
            if (pos_ < text_.size() && text_[pos_] == ' ') ++pos_;
            // `- key: value` is one mapping. Its keys sit on the dash line and on deeper lines.
            out.push_back(PlainKeyAhead() ? BlockMapping(Column()) : value(item_indent + 1));
            // The next dash is one column past the sequence indent (`-` plus its following space).
            // Resume at the dash itself. The space after `-` belongs to the item, not the indent.
            if (!NextLine(item_indent)) break;
        }
        return out;
    }

    Json BlockMapping(int min_indent) {
        Json out = Json::object();
        const int key_indent = Column();
        // A sequence item's first key shares its line with the dash, so later keys are deeper.
        int nested_indent = -1;
        while (pos_ < text_.size() && PlainKeyAhead() && Column() >= min_indent) {
            const int here = Column();
            if (!out.empty() && here != key_indent && here != nested_indent) break;
            if (out.empty() && here > key_indent) nested_indent = here;
            const std::size_t before = pos_;
            const std::string key = Plain(true);
            if (key.find(':') != std::string::npos) {
                throw ParseError("key [" + key + "] from " + std::to_string(before) + " to " + std::to_string(pos_) +
                                 " byte " + std::to_string(static_cast<int>(text_[before])));
            }
            SkipSpaceAndComments();
            Json child;
            if (pos_ < text_.size() && (text_[pos_] == '\n' || text_[pos_] == '\r' || text_[pos_] == '#')) {
                const std::size_t saved = pos_;
                if (!NextLine(here + 1)) Fail("a mapping value is missing");
                if (Column() <= here) {
                    pos_ = saved;
                    child = nullptr;
                } else {
                    child = value(here + 1);
                }
            } else {
                child = value(here + 1);
            }
            out[key] = std::move(child);
            if (!NextLine(min_indent)) break;
        }
        return out;
    }

    int Column() const {
        std::size_t start = pos_;
        while (start > 0 && text_[start - 1] != '\n') --start;
        return static_cast<int>(pos_ - start);
    }

    Json FlowSequence() {
        ++pos_;
        Json out = Json::array();
        for (;;) {
            SkipFlowSpace();
            if (pos_ < text_.size() && text_[pos_] == ']') {
                ++pos_;
                return out;
            }
            const std::size_t item_start = pos_;
            out.push_back(FlowValue());
            SkipFlowSpace();
            if (pos_ < text_.size() && text_[pos_] == ',') ++pos_;
            // A stray `}` ends a plain scalar without being consumed; without this check the loop would
            // never move and the list would grow until memory ran out.
            if (pos_ == item_start) Fail("unexpected character in a flow sequence");
        }
    }

    Json FlowMapping() {
        ++pos_;
        Json out = Json::object();
        for (;;) {
            SkipFlowSpace();
            if (pos_ < text_.size() && text_[pos_] == '}') {
                ++pos_;
                return out;
            }
            std::string key;
            if (pos_ < text_.size() && (text_[pos_] == '"' || text_[pos_] == '\'')) {
                key = Quoted().get<std::string>();
                SkipFlowSpace();
                if (pos_ == text_.size() || text_[pos_] != ':') Fail("a mapping key has no value");
                ++pos_;
            } else {
                key = Plain(true);
                while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back())) != 0) key.pop_back();
            }
            SkipFlowSpace();
            out[key] = FlowValue();
            SkipFlowSpace();
            if (pos_ < text_.size() && text_[pos_] == ',') ++pos_;
        }
    }

    Json FlowValue() {
        SkipFlowSpace();
        if (pos_ == text_.size() || text_[pos_] == '\n' || text_[pos_] == '\r') {
            Fail("a flow collection is missing its closer");
        }
        if (text_[pos_] == '[') return FlowSequence();
        if (text_[pos_] == '{') return FlowMapping();
        if (text_[pos_] == '"' || text_[pos_] == '\'') return Quoted();
        const std::string raw = Plain(false);
        return ScalarFrom(raw);
    }

    Json ScalarFrom(const std::string& raw) {
        if (raw == "null" || raw == "~" || raw == "Null" || raw == "NULL" || raw.empty()) return nullptr;
        if (raw == "true" || raw == "True" || raw == "TRUE") return true;
        if (raw == "false" || raw == "False" || raw == "FALSE") return false;
        const bool numeric =
            !raw.empty() && (std::isdigit(static_cast<unsigned char>(raw[0])) != 0 || raw[0] == '-' || raw[0] == '+');
        if (numeric && raw.find_first_not_of("0123456789+-") == std::string::npos) {
            try {
                std::size_t used = 0;
                const long long value = std::stoll(raw, &used);
                if (used == raw.size()) return Json(value);
            } catch (const std::exception&) {
            }
        }
        return Json(raw);
    }

    // Flow collections in these files stay on one line. Crossing a newline would
    // treat the next mapping value as another flow item.
    void SkipFlowSpace() {
        while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t')) ++pos_;
    }

    Json Scalar() {
        SkipSpaceAndComments();
        if (pos_ == text_.size()) Fail("unexpected end of file");
        if (text_[pos_] == '"' || text_[pos_] == '\'') return Quoted();
        return ScalarFrom(Plain(false));
    }

    Json Quoted() {
        const char quote = text_[pos_++];
        std::string out;
        while (pos_ < text_.size() && text_[pos_] != quote) {
            // YAML single quotes escape a quote by doubling it.
            if (quote == '\'' && text_[pos_] == '\'' && pos_ + 1 < text_.size() && text_[pos_ + 1] == '\'') {
                out.push_back('\'');
                pos_ += 2;
                continue;
            }
            if (text_[pos_] == '\\' && quote == '"' && pos_ + 1 < text_.size()) {
                const char escaped = text_[++pos_];
                if (escaped == 'n')
                    out.push_back('\n');
                else if (escaped == 't')
                    out.push_back('\t');
                else
                    out.push_back(escaped);
                ++pos_;
                continue;
            }
            out.push_back(text_[pos_++]);
        }
        if (pos_ == text_.size()) Fail("unterminated quoted string");
        ++pos_;
        return Json(out);
    }

    // Reads a plain scalar. `key` stops at the `:` that ends a mapping key.
    std::string Plain(bool key) {
        SkipSpaceAndComments();
        const std::size_t start = pos_;
        if (key) {
            while (pos_ < text_.size() && text_[pos_] != ':' && text_[pos_] != '\n') ++pos_;
            if (pos_ == text_.size() || text_[pos_] != ':') Fail("a mapping key has no value");
            const std::string out(text_.substr(start, pos_ - start));
            ++pos_;
            return out;
        }
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == '\n' || c == '#' || c == ',' || c == ']' || c == '}') break;
            ++pos_;
        }
        std::size_t end = pos_;
        while (end > start && std::isspace(static_cast<unsigned char>(text_[end - 1])) != 0) --end;
        return std::string(text_.substr(start, end - start));
    }
};

Json YamlToJsonText(const Json& node) {
    if (node.is_string()) {
        try {
            return Json::parse(node.get<std::string>());
        } catch (const Json::exception&) {
            return node;
        }
    }
    return node;
}

}  // namespace

std::vector<Json> ParseYamlDefinitions(std::string_view text) {
    if (std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c) != 0; })) {
        throw ParseError("the YAML file must be a list of flag entries");
    }
    const Json doc = YamlReader(text).Document();
    if (!doc.is_array()) throw ParseError("the YAML file must be a list of flag entries");
    struct Entry {
        std::string name;
        Json data;
    };
    std::vector<Entry> entries;
    for (const auto& item : doc) {
        if (!item.is_object() || item.size() != 1) {
            throw ParseError("every YAML entry must be a `flag: {treatment, ...}` mapping");
        }
        const auto it = item.begin();
        if (!it->is_object()) throw ParseError("the entry for " + it.key() + " must be a mapping");
        entries.push_back(Entry{it.key(), *it});
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.name < b.name; });
    std::vector<Json> flags;
    for (std::size_t i = 0; i < entries.size();) {
        std::size_t j = i + 1;
        while (j < entries.size() && entries[j].name == entries[i].name) ++j;
        Json whitelist = Json::array();
        Json all_keys = Json::array();
        Json configs = Json::object();
        for (std::size_t k = i; k < j; ++k) {
            const Json& data = entries[k].data;
            const auto treatment_node = data.find("treatment");
            const auto treatment = treatment_node == data.end() ? std::nullopt : YamlScalar(*treatment_node);
            if (!treatment) {
                throw ParseError("no treatment for [" + entries[i].name + "] keys " +
                                 data.dump(-1, ' ', false, Json::error_handler_t::replace));
            }
            const auto keys = data.find("keys");
            if (keys != data.end() && !keys->is_null()) {
                std::vector<std::string> kept;
                if (keys->is_array()) {
                    for (const auto& key : *keys) {
                        if (key.is_string()) kept.push_back(key.get<std::string>());
                    }
                } else if (keys->is_string()) {
                    kept.push_back(keys->get<std::string>());
                }
                whitelist.push_back(WhitelistCondition(std::move(kept), *treatment));
            } else {
                all_keys.push_back(AllKeysCondition(*treatment));
            }
            const auto config = data.find("config");
            if (config != data.end()) {
                if (config->is_string())
                    configs[*treatment] = *config;
                else if (config->is_null())
                    configs[*treatment] = nullptr;
                else
                    configs[*treatment] = YamlToJsonText(*config).dump(-1, ' ', false, Json::error_handler_t::replace);
            }
        }
        for (auto& c : all_keys) whitelist.push_back(std::move(c));
        flags.push_back(MakeFlag(entries[i].name, std::move(whitelist), std::move(configs)));
        i = j;
    }
    return flags;
}

namespace {

// Storage is newer than a file with an explicit till, so the file is ignored.
bool Stale(std::int64_t storage_cn, std::int64_t till) { return storage_cn > till && till != -1; }

bool PassesFilter(const std::unordered_set<std::string>& filter, const StringSet& sets) {
    if (filter.empty()) return true;
    return std::any_of(sets.begin(), sets.end(), [&](const std::string& s) { return filter.count(s) > 0; });
}

void CollectSegments(std::unordered_set<std::string>& out, const std::vector<Condition>& conditions) {
    for (const auto& condition : conditions) {
        for (const auto& matcher : condition.matchers) {
            if (const auto* segment = std::get_if<kind::InSegment>(&matcher.kind)) out.insert(segment->segment);
        }
    }
}

std::vector<Flag> CompileFlags(const std::vector<Json>& raw) {
    std::vector<Flag> flags;
    for (const auto& item : raw) {
        try {
            flags.push_back(Flag::FromJson(item));
        } catch (const ParseError&) {
            // A flag that cannot be parsed is skipped, as the reference SDK logs and drops it.
        }
    }
    return flags;
}

}  // namespace

LocalhostStore::LocalhostStore(std::unordered_set<std::string> flag_sets_filter)
    : filter_(std::move(flag_sets_filter)), state_(std::make_shared<const State>()) {}

const Flag* LocalhostStore::flag(std::string_view name) const {
    const auto it = state().flags.find(std::string(name));
    return it == state().flags.end() ? nullptr : &it->second;
}

const RuleBasedSegment* LocalhostStore::rule_based_segment(std::string_view name) const {
    const auto it = state().rule_based_segments.find(std::string(name));
    return it == state().rule_based_segments.end() ? nullptr : &it->second;
}

bool LocalhostStore::SegmentContains(std::string_view segment, std::string_view key) const {
    const auto it = state().segments.find(std::string(segment));
    return it != state().segments.end() && it->second.keys.count(std::string(key)) > 0;
}

std::int64_t LocalhostStore::FlagChangeNumber() const { return state().flag_change_number; }

std::int64_t LocalhostStore::RuleBasedSegmentChangeNumber() const { return state().rbs_change_number; }

std::optional<std::int64_t> LocalhostStore::SegmentChangeNumber(std::string_view name) const {
    const auto it = state().segments.find(std::string(name));
    if (it == state().segments.end()) return std::nullopt;
    return it->second.change_number;
}

std::unordered_set<std::string> LocalhostStore::ReferencedSegmentNames() const {
    std::unordered_set<std::string> names;
    for (const auto& entry : state().flags) CollectSegments(names, entry.second.conditions);
    for (const auto& entry : state().rule_based_segments) {
        CollectSegments(names, entry.second.conditions);
        for (const auto& excluded : entry.second.excluded_segments) {
            if (excluded.kind == ExcludedSegmentType::kStandard) names.insert(excluded.name);
        }
    }
    return names;
}

std::unordered_set<std::string> LocalhostStore::UpdateFlags(std::vector<Flag> flags, std::int64_t till) {
    auto next = std::make_shared<State>(state());
    std::unordered_set<std::string> segments;
    for (auto& flag : flags) {
        if (flag.status == Status::kActive && PassesFilter(filter_, flag.sets)) {
            CollectSegments(segments, flag.conditions);
            next->flags.insert_or_assign(flag.name, std::move(flag));
        } else {
            next->flags.erase(flag.name);
        }
    }
    next->flag_change_number = till;
    state_ = std::move(next);
    return segments;
}

void LocalhostStore::ReplaceFlags(std::vector<Flag> flags, std::int64_t till) {
    auto next = std::make_shared<State>(state());
    StringSet keep;
    for (const auto& flag : flags) keep.insert(flag.name);
    for (auto it = next->flags.begin(); it != next->flags.end();) {
        it = keep.count(it->first) == 0 ? next->flags.erase(it) : std::next(it);
    }
    for (auto& flag : flags) next->flags.insert_or_assign(flag.name, std::move(flag));
    next->flag_change_number = till;
    state_ = std::move(next);
}

std::unordered_set<std::string> LocalhostStore::UpdateRuleBasedSegments(std::vector<RuleBasedSegment> segments,
                                                                        std::int64_t till) {
    auto next = std::make_shared<State>(state());
    std::unordered_set<std::string> referenced;
    for (auto& segment : segments) {
        if (segment.status == Status::kActive) {
            CollectSegments(referenced, segment.conditions);
            for (const auto& excluded : segment.excluded_segments) {
                if (excluded.kind == ExcludedSegmentType::kStandard) referenced.insert(excluded.name);
            }
            next->rule_based_segments.insert_or_assign(segment.name, std::move(segment));
        } else {
            next->rule_based_segments.erase(segment.name);
        }
    }
    next->rbs_change_number = till;
    state_ = std::move(next);
    return referenced;
}

void LocalhostStore::PutSegment(std::string name, std::vector<std::string> keys, std::int64_t till) {
    auto next = std::make_shared<State>(state());
    Segment segment;
    segment.keys.insert(keys.begin(), keys.end());
    segment.change_number = till;
    next->segments.insert_or_assign(std::move(name), std::move(segment));
    state_ = std::move(next);
}

void LocalhostStore::UpdateSegment(std::string_view name, const std::vector<std::string>& added,
                                   const std::vector<std::string>& removed, std::int64_t till) {
    auto next = std::make_shared<State>(state());
    Segment segment = next->segments[std::string(name)];
    for (const auto& key : removed) segment.keys.erase(key);
    segment.keys.insert(added.begin(), added.end());
    segment.change_number = till;
    next->segments.insert_or_assign(std::string(name), std::move(segment));
    state_ = std::move(next);
}

// Applies parsed definitions unless they are older than what is stored. Returns the standard
// segments the applied definitions reference and that are not stored yet.
std::unordered_set<std::string> ApplyJson(LocalhostStore& store, const JsonDefinitions& defs) {
    std::unordered_set<std::string> segments;
    if (!Stale(store.FlagChangeNumber(), defs.flags.till)) {
        segments = store.UpdateFlags(CompileFlags(defs.flags.items), defs.flags.till);
    }
    if (!Stale(store.RuleBasedSegmentChangeNumber(), defs.rule_based_segments.till)) {
        std::vector<RuleBasedSegment> compiled;
        for (const auto& item : defs.rule_based_segments.items) {
            try {
                compiled.push_back(RuleBasedSegment::FromJson(item));
            } catch (const ParseError&) {
            }
        }
        auto referenced = store.UpdateRuleBasedSegments(std::move(compiled), defs.rule_based_segments.till);
        segments.insert(referenced.begin(), referenced.end());
    }
    std::unordered_set<std::string> fresh;
    for (const auto& name : segments) {
        if (!store.SegmentChangeNumber(name)) fresh.insert(name);
    }
    return fresh;
}

void ApplyStatic(LocalhostStore& store, const std::vector<Json>& raw) { store.ReplaceFlags(CompileFlags(raw), 0); }

}  // namespace split::core
