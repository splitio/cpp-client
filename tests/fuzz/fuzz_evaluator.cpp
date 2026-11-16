// libFuzzer target: the evaluator. Random flag and rule-based-segment definitions are evaluated for a
// random key and random attributes. Evaluate() must never throw (it is noexcept, so an escape ends the
// process), must not hang, must not trip a sanitizer, and must give the same answer twice.
//
// Input: one flag-selector byte (bit 0 picks the browser attribute rules, bit 1 adds a segment that
// contains the key), then four NUL-separated parts: the flag JSON, a rule-based segment JSON, the key and
// the attributes JSON.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "core/evaluator.hpp"
#include "core/json.hpp"
#include "core/model.hpp"
#include "server_side/localhost_file.hpp"

namespace {

using split::core::Json;

std::vector<std::string_view> Parts(std::string_view text, std::size_t count) {
    std::vector<std::string_view> parts;
    while (parts.size() + 1 < count) {
        const auto at = text.find('\0');
        if (at == std::string_view::npos) break;
        parts.push_back(text.substr(0, at));
        text.remove_prefix(at + 1);
    }
    parts.push_back(text);
    parts.resize(count);
    return parts;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) return 0;
    const std::uint8_t selector = data[0];
    const auto parts = Parts(std::string_view(reinterpret_cast<const char*>(data) + 1, size - 1), 4);

    split::core::ParseOptions options;
    if ((selector & 1) != 0) options.attribute_rules = split::core::AttributeRules::kBrowser;

    split::core::LocalhostStore store;
    std::string flag_name;
    try {
        auto flag = split::core::Flag::Parse(parts[0], options);
        flag_name = flag.name;
        std::vector<split::core::Flag> flags;
        flags.push_back(std::move(flag));
        const auto segments = store.UpdateFlags(std::move(flags), 1);
        for (const auto& segment : segments) {
            std::vector<std::string> keys;
            if ((selector & 2) != 0) keys.emplace_back(parts[2]);
            store.PutSegment(segment, std::move(keys), 1);
        }
    } catch (const split::core::ParseError&) {
        return 0;
    }
    try {
        std::vector<split::core::RuleBasedSegment> segments;
        segments.push_back(split::core::RuleBasedSegment::Parse(parts[1], options));
        store.UpdateRuleBasedSegments(std::move(segments), 1);
    } catch (const split::core::ParseError&) {
    }

    const Json attributes = Json::parse(parts[3], nullptr, false);
    const Json* attrs = attributes.is_object() ? &attributes : nullptr;
    const std::string key(parts[2]);

    const split::core::LocalEvaluator evaluator;
    const auto first = evaluator.Evaluate(store, key, std::nullopt, flag_name, attrs);
    const auto second = evaluator.Evaluate(store, key, std::nullopt, flag_name, attrs);
    if (first.treatment != second.treatment || first.label != second.label || first.config != second.config) {
        __builtin_trap();
    }
    return 0;
}
