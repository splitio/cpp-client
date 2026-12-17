#include <string>
#include <vector>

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

SPLIT_TEST(fallback_treatment_names_follow_the_regex_at_its_edges) {
    for (const char* ok : {"a", "z", "A", "Z", "0", "9", "0.5", "9z", "a-b_c9", "Z9-", "1.2.3", "abc\n"}) {
        CHECK(MatchesTreatmentRegex(ok));
    }
    for (const char* bad :
         {"", "\n", "-a", "_a", ".5", "a.b", "a b", "a\n\n", "é", "a:b", "@", "[", "`", "{", "/", ":"}) {
        CHECK(!MatchesTreatmentRegex(bad));
    }
    // first characters just outside each range
    CHECK(!MatchesTreatmentRegex("@a"));
    CHECK(!MatchesTreatmentRegex("[a"));
    CHECK(!MatchesTreatmentRegex("`a"));
    CHECK(!MatchesTreatmentRegex("{a"));
    CHECK(!MatchesTreatmentRegex("/1"));
    CHECK(!MatchesTreatmentRegex(":1"));
    CHECK(!MatchesTreatmentRegex("a@"));
    CHECK(!MatchesTreatmentRegex("a["));
    CHECK(!MatchesTreatmentRegex("a`"));
    CHECK(!MatchesTreatmentRegex("a{"));
    CHECK(!MatchesTreatmentRegex("a/"));
    CHECK(!MatchesTreatmentRegex("a:"));
}

SPLIT_TEST(fallback_treatment_length_limit_counts_characters_not_bytes) {
    FallbackTreatmentsConfig cfg;
    cfg.global = FallbackTreatment{std::string(100, 'a'), std::nullopt};
    auto [kept, warnings] = cfg.sanitized();
    CHECK(kept.global.has_value());
    CHECK(warnings.empty());
    cfg.global = FallbackTreatment{std::string(101, 'a'), std::nullopt};
    auto [dropped, more] = cfg.sanitized();
    CHECK(!dropped.global.has_value());
    CHECK_EQ(more.size(), static_cast<std::size_t>(2));
}

SPLIT_TEST(fallback_warnings_for_discarded_flags_come_out_in_name_order) {
    FallbackTreatmentsConfig cfg;
    for (const char* name : {"zeta", "alpha", "mid", "beta"})
        cfg.by_flag.emplace(name, FallbackTreatment{"bad value", std::nullopt});
    const auto [kept, warnings] = cfg.sanitized();
    CHECK(kept.by_flag.empty());
    std::vector<std::string> flags;
    for (const auto& w : warnings) {
        const auto at = w.find("feature flag ");
        if (at != std::string::npos) flags.push_back(w.substr(at + 13, w.find(' ', at + 13) - at - 13));
    }
    CHECK(flags == (std::vector<std::string>{"alpha", "beta", "mid", "zeta"}));
}
