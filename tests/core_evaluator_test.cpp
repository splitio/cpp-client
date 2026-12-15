#include <string>
#include <unordered_map>

#include "check.hpp"
#include "core/evaluator.hpp"

using namespace split::core;

namespace {

class Data : public EvaluationData {
public:
    std::unordered_map<std::string, Flag> flags;

    const Flag* flag(std::string_view name) const override {
        const auto it = flags.find(std::string(name));
        return it == flags.end() ? nullptr : &it->second;
    }
    const RuleBasedSegment* rule_based_segment(std::string_view) const override { return nullptr; }
    bool SegmentContains(std::string_view, std::string_view) const override { return false; }
    void Add(Flag flag) { flags.emplace(flag.name, std::move(flag)); }
};

Flag MakeFlag(const std::string& name, const Json& matcher) {
    return Flag::FromJson(
        Json{{"name", name},
             {"trafficTypeName", "user"},
             {"seed", 1},
             {"status", "ACTIVE"},
             {"killed", false},
             {"defaultTreatment", "off"},
             {"changeNumber", 7},
             {"algo", 2},
             {"conditions", Json::array({{{"conditionType", "ROLLOUT"},
                                          {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                          {"partitions", Json::array({{{"treatment", "on"}, {"size", 100}}})},
                                          {"label", "rule"}}})}});
}

Json Dependency(const std::string& target) {
    return Json{{"matcherType", "IN_SPLIT_TREATMENT"},
                {"negate", false},
                {"dependencyMatcherData", {{"split", target}, {"treatments", Json::array({"on"})}}}};
}

}  // namespace

SPLIT_TEST(evaluator_nested_evaluations_do_not_use_fallback_treatments) {
    FallbackTreatmentsConfig fallback;
    fallback.global = FallbackTreatment{"on", std::nullopt};
    LocalEvaluator evaluator(fallback);
    Data data;
    data.Add(MakeFlag("dependency", Dependency("missing")));
    Flag prerequisite = MakeFlag("prerequisite", Json{{"matcherType", "ALL_KEYS"}, {"negate", false}});
    prerequisite.prerequisites.push_back(Prerequisite{"missing", {"on"}});
    data.Add(std::move(prerequisite));

    CHECK_EQ(evaluator.Evaluate(data, "k", std::nullopt, "dependency", nullptr).treatment, std::string("off"));
    CHECK_EQ(evaluator.Evaluate(data, "k", std::nullopt, "prerequisite", nullptr).treatment, std::string("off"));
    CHECK_EQ(evaluator.Evaluate(data, "k", std::nullopt, "missing", nullptr).treatment, std::string("on"));
}
