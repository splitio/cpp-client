#include <string>

#include "check.hpp"
#include "core/fallback.hpp"

using namespace split::core;

SPLIT_TEST(fallback_resolves_by_flag_then_global) {
    FallbackTreatmentsConfig cfg;
    cfg.global = FallbackTreatment{"g", std::nullopt};
    cfg.by_flag.emplace("f", FallbackTreatment{"x", std::string("{}")});

    auto [t1, c1, l1] = cfg.Resolve("f", std::string("killed"));
    CHECK_EQ(t1, std::string("x"));
    CHECK(c1 == std::optional<std::string>("{}"));
    CHECK(l1 == std::optional<std::string>("fallback - killed"));

    auto [t2, c2, l2] = cfg.Resolve("other", std::nullopt);
    CHECK_EQ(t2, std::string("g"));
    CHECK(!c2 && !l2);

    auto [t3, c3, l3] = FallbackTreatmentsConfig{}.Resolve("f", std::string("l"));
    CHECK_EQ(t3, std::string("control"));
    CHECK(!c3);
    CHECK(l3 == std::optional<std::string>("l"));
}

SPLIT_TEST(fallback_sanitizes_invalid_entries) {
    FallbackTreatmentsConfig cfg;
    cfg.global = FallbackTreatment{"bad value", std::nullopt};
    cfg.by_flag.emplace("ok", FallbackTreatment{"on", std::nullopt});
    cfg.by_flag.emplace("bad flag", FallbackTreatment{"on", std::nullopt});
    cfg.by_flag.emplace("long", FallbackTreatment{std::string(101, 'a'), std::nullopt});
    auto [clean, warnings] = cfg.sanitized();
    CHECK(!clean.global);
    CHECK_EQ(clean.by_flag.size(), std::size_t(1));
    CHECK(clean.by_flag.count("ok") == 1);
    CHECK_EQ(warnings.size(), std::size_t(5));
}

SPLIT_TEST(fallback_treatment_regex) {
    CHECK(MatchesTreatmentRegex("1.2.3"));
    CHECK(MatchesTreatmentRegex("on\n"));
    CHECK(MatchesTreatmentRegex("v2_beta-1"));
    CHECK(!MatchesTreatmentRegex("-on"));
    CHECK(!MatchesTreatmentRegex("on.1"));
    CHECK(!MatchesTreatmentRegex(""));
    CHECK(!MatchesTreatmentRegex("\n"));
    CHECK(!MatchesTreatmentRegex("on\n\n"));
}
