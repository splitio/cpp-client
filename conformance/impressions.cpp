#include <algorithm>
#include <tuple>

#include "cases.hpp"
#include "core/impressions.hpp"

namespace split_conformance {
namespace {

using split::core::Impression;

std::optional<std::string> OptionalString(const Json& value, const char* key) {
    const auto found = value.find(key);
    if (found == value.end() || found->is_null()) return std::nullopt;
    return found->get<std::string>();
}

std::optional<std::int64_t> OptionalInt(const Json& value, const char* key) {
    const auto found = value.find(key);
    if (found == value.end() || found->is_null()) return std::nullopt;
    return found->get<std::int64_t>();
}

Impression ImpressionFrom(const Json& raw) {
    Impression impression;
    impression.key_name = raw.value("keyName", std::string());
    impression.feature = raw.value("feature", std::string());
    impression.treatment = raw.value("treatment", std::string());
    impression.label = OptionalString(raw, "label");
    impression.change_number = OptionalInt(raw, "changeNumber");
    impression.bucketing_key = OptionalString(raw, "bucketingKey");
    impression.time = raw.value("time", std::int64_t{0});
    impression.properties = OptionalString(raw, "properties");
    return impression;
}

Json HashCase(const Json& case_doc) {
    const Impression impression = ImpressionFrom(case_doc.at("impression"));
    return Json{{"hashInput", split::core::HashInput(impression)}, {"hash", split::core::ImpressionHash(impression)}};
}

Json OptimizedCase(const Json& case_doc) {
    const std::int64_t now = case_doc.value("nowMs", std::int64_t{0});
    split::core::Strategy strategy(split::core::ImpressionsMode::kOptimized);
    Json steps = Json::array();
    for (const Json& step : case_doc.value("steps", Json::array())) {
        split::core::ProcessedImpressions out = strategy.Process({ImpressionFrom(step.at("impression"))}, now);
        const Json previous = out.for_listener.empty() || !out.for_listener[0].previous_time
                                  ? Json(nullptr)
                                  : Json(*out.for_listener[0].previous_time);
        steps.push_back(Json{{"previousTime", previous}, {"sent", out.to_log.size() == 1}});
    }
    return steps;
}

Json CountCase(const Json& case_doc) {
    std::vector<Impression> impressions;
    for (const Json& raw : case_doc.value("impressions", Json::array())) {
        impressions.push_back(ImpressionFrom(raw));
    }
    split::core::Counter counter;
    counter.Track(impressions, 1);
    std::vector<split::core::CountPerFeature> counts = counter.PopAll();
    std::sort(counts.begin(), counts.end(), [](const auto& a, const auto& b) {
        return std::tie(a.feature, a.time_frame) < std::tie(b.feature, b.time_frame);
    });
    Json out = Json::array();
    for (const split::core::CountPerFeature& count : counts) {
        out.push_back(Json{{"feature", count.feature}, {"timeFrame", count.time_frame}, {"count", count.count}});
    }
    return out;
}

}  // namespace

std::vector<CaseResult> RunImpressions(const Json& doc) {
    std::vector<CaseResult> results;
    for (const Json& case_doc : doc.value("cases", Json::array())) {
        const std::string op = case_doc.value("op", std::string());
        Json actual;
        if (op == "hash") {
            actual = HashCase(case_doc);
        } else if (op == "optimized") {
            actual = OptimizedCase(case_doc);
        } else if (op == "count") {
            actual = CountCase(case_doc);
        } else {
            actual = Json{{"exception", "unknown op " + op}};
        }
        results.push_back(CaseResult{case_doc.value("id", std::string()), case_doc.value("expected", Json()), actual});
    }
    return results;
}

}  // namespace split_conformance
