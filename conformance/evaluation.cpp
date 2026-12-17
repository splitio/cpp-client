// Executor for the `evaluation` case kind.

#include <limits>
#include <optional>
#include <string>
#include <unordered_map>

#include "cases.hpp"
#include "core/error.hpp"
#include "core/evaluator.hpp"

namespace split_conformance {

using namespace split::core;

namespace {

class Data : public EvaluationData {
public:
    std::unordered_map<std::string, Flag> flags;
    std::unordered_map<std::string, RuleBasedSegment> rule_based_segments;
    std::unordered_map<std::string, StringSet> segments;

    const Flag* flag(std::string_view name) const override {
        const auto it = flags.find(std::string(name));
        return it == flags.end() ? nullptr : &it->second;
    }
    const RuleBasedSegment* rule_based_segment(std::string_view name) const override {
        const auto it = rule_based_segments.find(std::string(name));
        return it == rule_based_segments.end() ? nullptr : &it->second;
    }
    bool SegmentContains(std::string_view segment, std::string_view key) const override {
        const auto it = segments.find(std::string(segment));
        return it != segments.end() && it->second.count(std::string(key)) > 0;
    }
};

std::optional<FallbackTreatment> FallbackItem(const Json* v) {
    if (v == nullptr || !v->is_object()) return std::nullopt;
    const auto t = v->find("treatment");
    if (t == v->end() || !t->is_string()) return std::nullopt;
    FallbackTreatment f{t->get<std::string>(), std::nullopt};
    const auto c = v->find("config");
    if (c != v->end() && c->is_string()) f.config = c->get<std::string>();
    return f;
}

FallbackTreatmentsConfig Fallback(const Json& doc) {
    FallbackTreatmentsConfig out;
    const auto raw = doc.find("fallbackTreatments");
    if (raw == doc.end() || !raw->is_object()) return out;
    const auto g = raw->find("global");
    out.global = FallbackItem(g == raw->end() ? nullptr : &*g);
    const auto by = raw->find("byFlag");
    if (by != raw->end() && by->is_object()) {
        for (auto it = by->begin(); it != by->end(); ++it) {
            if (auto f = FallbackItem(&it.value())) out.by_flag.emplace(it.key(), std::move(*f));
        }
    }
    return out;
}

const Json& Member(const Json& doc, const char* name) {
    static const Json null;
    if (!doc.is_object()) return null;
    const auto it = doc.find(name);
    return it == doc.end() ? null : *it;
}

// Loads definitions; the error string names what failed, as the Rust runner reports it.
std::optional<std::string> Load(const Json& doc, Data& data) {
    try {
        for (const auto& raw : Member(doc, "flags")) {
            try {
                Flag f = Flag::FromJson(raw);
                data.flags.emplace(f.name, std::move(f));
            } catch (const ParseError& e) {
                return std::string("flag: ") + e.what();
            }
        }
        for (const auto& raw : Member(doc, "ruleBasedSegments")) {
            try {
                RuleBasedSegment s = RuleBasedSegment::FromJson(raw);
                data.rule_based_segments.emplace(s.name, std::move(s));
            } catch (const ParseError& e) {
                return std::string("rule-based segment: ") + e.what();
            }
        }
        const Json& segments = Member(doc, "segments");
        if (segments.is_object()) {
            for (auto it = segments.begin(); it != segments.end(); ++it) {
                StringSet keys;
                if (it->is_array()) {
                    for (const auto& k : *it) {
                        if (k.is_string()) keys.insert(k.get<std::string>());
                    }
                }
                data.segments.emplace(it.key(), std::move(keys));
            }
        }
    } catch (const std::exception& e) {
        return std::string("load: ") + e.what();
    }
    return std::nullopt;
}

Json OptionalJson(const std::optional<std::string>& v) { return v ? Json(*v) : Json(); }

std::string StringMember(const Json& c, const char* name) {
    const Json& v = Member(c, name);
    return v.is_string() ? v.get<std::string>() : std::string();
}

// The differential generator cannot write NaN or infinity in JSON, so it writes {"$float": "nan"|"inf"|"-inf"}
// where an attribute holds one.
Json ReviveNonFinite(const Json& v) {
    if (v.is_object() && v.size() == 1 && v.contains("$float") && v["$float"].is_string()) {
        const std::string kind = v["$float"].get<std::string>();
        if (kind == "nan") return Json(std::numeric_limits<double>::quiet_NaN());
        if (kind == "inf") return Json(std::numeric_limits<double>::infinity());
        if (kind == "-inf") return Json(-std::numeric_limits<double>::infinity());
    }
    if (v.is_object()) {
        Json out = Json::object();
        for (auto it = v.begin(); it != v.end(); ++it) out[it.key()] = ReviveNonFinite(it.value());
        return out;
    }
    if (v.is_array()) {
        Json out = Json::array();
        for (const auto& item : v) out.push_back(ReviveNonFinite(item));
        return out;
    }
    return v;
}

}  // namespace

std::vector<CaseResult> RunEvaluation(const Json& doc) {
    Data data;
    const auto error = Load(doc, data);
    const LocalEvaluator evaluator(Fallback(doc));
    std::vector<CaseResult> out;
    for (const auto& c : Member(doc, "cases")) {
        Json actual;
        if (error) {
            actual = Json{{"exception", *error}};
        } else {
            const std::string key = StringMember(c, "key");
            const std::string flag = StringMember(c, "flag");
            const Json& bk = Member(c, "bucketingKey");
            std::optional<std::string_view> bucketing;
            if (bk.is_string()) bucketing = bk.get_ref<const std::string&>();
            const Json attrs = ReviveNonFinite(Member(c, "attributes"));
            const auto r = evaluator.Evaluate(data, key, bucketing, flag, attrs.is_object() ? &attrs : nullptr);
            actual = Json{
                {"treatment", r.treatment}, {"label", OptionalJson(r.label)}, {"config", OptionalJson(r.config)}};
        }
        out.push_back(CaseResult{StringMember(c, "id"), Member(c, "expected"), std::move(actual)});
    }
    return out;
}

}  // namespace split_conformance
