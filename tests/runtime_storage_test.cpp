#include <atomic>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "check.hpp"
#include "runtime/api.hpp"
#include "runtime/storage.hpp"

using namespace split::runtime;
using split::core::Flag;
using split::core::Json;

namespace {

Flag MakeFlag(const std::string& name, const std::vector<std::string>& sets, const std::string& status,
              const std::string& segment = "", std::int64_t change_number = 5) {
    const Json matcher = segment.empty() ? Json{{"matcherType", "ALL_KEYS"}, {"negate", false}}
                                         : Json{{"matcherType", "IN_SEGMENT"},
                                                {"negate", false},
                                                {"userDefinedSegmentMatcherData", {{"segmentName", segment}}}};
    return Flag::FromJson(Json{
        {"name", name},
        {"seed", 1},
        {"killed", false},
        {"defaultTreatment", "off"},
        {"trafficTypeName", "user"},
        {"status", status},
        {"changeNumber", change_number},
        {"sets", sets},
        {"conditions", Json::array({Json{{"conditionType", "ROLLOUT"},
                                         {"label", "in segment"},
                                         {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                         {"partitions", Json::array({Json{{"treatment", "on"}, {"size", 100}}})}}})}});
}

split::core::RuleBasedSegment Rbs(const std::string& name, const std::string& status, const std::string& excluded) {
    return split::core::RuleBasedSegment::FromJson(
        Json{{"name", name},
             {"status", status},
             {"changeNumber", 5},
             {"trafficTypeName", "user"},
             {"excluded",
              {{"keys", Json::array()}, {"segments", Json::array({Json{{"name", excluded}, {"type", "standard"}}})}}},
             {"conditions", Json::array()}});
}

}  // namespace

SPLIT_TEST(storage_filter_sets_and_indexes) {
    InMemoryStorage st(FlagSetsFilter({"a", "b"}));
    auto [segs, changed] =
        st.UpdateFlags({MakeFlag("f1", {"a"}, "ACTIVE", "s1"), MakeFlag("f2", {"c"}, "ACTIVE")}, 10, false);
    CHECK(segs == NameSet{"s1"});
    CHECK_EQ(changed.size(), static_cast<std::size_t>(1));
    const auto snap = st.snapshot();
    CHECK(snap->flag("f1") != nullptr && snap->flag("f2") == nullptr);
    CHECK(snap->FlagNamesBySets({"a", "c"}) == std::vector<std::string>{"f1"});
    CHECK(snap->TrafficTypeExists("user"));
    CHECK_EQ(snap->flag_change_number(), static_cast<std::int64_t>(10));
    st.UpdateFlags({MakeFlag("f1", {"a"}, "ARCHIVED")}, 11, false);
    const auto after = st.snapshot();
    CHECK(after->flag("f1") == nullptr && !after->TrafficTypeExists("user"));
    CHECK(snap->flag("f1") != nullptr);  // old snapshots stay valid
    CHECK(st.flag_sets_filter().QueryValue() == std::string("a,b"));
}

SPLIT_TEST(storage_segments_and_local_kill) {
    InMemoryStorage st;
    CHECK(!st.snapshot()->SegmentChangeNumber("s"));
    st.PutSegment("s", {"k1"}, 3);
    CHECK(st.UpdateSegment("s", {"k2"}, {"k1"}, 4));
    CHECK(!st.UpdateSegment("s", {"k2"}, {}, 5));
    const auto snap = st.snapshot();
    CHECK(snap->SegmentContains("s", "k2") && !snap->SegmentContains("s", "k1"));
    CHECK(snap->SegmentChangeNumber("s") == 5);
    st.UpdateFlags({MakeFlag("f", {}, "ACTIVE")}, 10, false);
    CHECK(!st.KillLocally("f", "x", 9));
    CHECK(st.KillLocally("f", "x", 12));
    const auto* f = st.snapshot()->flag("f");
    CHECK(f != nullptr && f->killed && f->default_treatment == "x" && f->change_number == 12);
}

SPLIT_TEST(storage_clear_drops_everything_first) {
    InMemoryStorage st;
    st.UpdateFlags({MakeFlag("a", {}, "ACTIVE"), MakeFlag("b", {}, "ACTIVE")}, 1, false);
    auto [segs, changed] = st.UpdateFlags({MakeFlag("c", {}, "ACTIVE")}, 2, true);
    CHECK(changed == (NameSet{"a", "b", "c"}));
    CHECK(st.snapshot()->FlagNames() == std::vector<std::string>{"c"});
}

SPLIT_TEST(storage_reads_while_writing_are_consistent) {
    InMemoryStorage st;
    std::thread writer([&] {
        for (int i = 0; i < 2000; ++i) st.UpdateFlags({MakeFlag("f" + std::to_string(i % 7), {}, "ACTIVE")}, i, false);
    });
    for (int i = 0; i < 2000; ++i) {
        const auto snap = st.snapshot();
        CHECK(snap->FlagCount() <= 7);
    }
    writer.join();
    CHECK_EQ(st.snapshot()->FlagCount(), static_cast<std::size_t>(7));
}

SPLIT_TEST(storage_older_flag_page_finishing_last_is_ignored) {
    InMemoryStorage st;
    st.UpdateFlags({MakeFlag("f", {"new"}, "ACTIVE", "", 30), MakeFlag("g", {}, "ACTIVE", "", 30)}, 30, false);
    auto [segs, changed] =
        st.UpdateFlags({MakeFlag("f", {"old"}, "ACTIVE", "", 20), MakeFlag("g", {}, "ARCHIVED", "", 20),
                        MakeFlag("h", {}, "ACTIVE", "s9", 20)},
                       20, false);
    CHECK(segs.empty() && changed.empty());
    auto snap = st.snapshot();
    CHECK_EQ(snap->flag_change_number(), static_cast<std::int64_t>(30));
    CHECK(snap->FlagNames() == (std::vector<std::string>{"f", "g"}));
    CHECK(snap->FlagNamesBySets({"new"}) == std::vector<std::string>{"f"});
    CHECK(snap->FlagNamesBySets({"old"}).empty());
    // A page at the stored change number carries the same data and is applied again.
    std::tie(segs, changed) = st.UpdateFlags({MakeFlag("f", {"new"}, "ACTIVE", "", 30)}, 30, false);
    CHECK(changed == NameSet{"f"});
    st.UpdateFlags({MakeFlag("g", {}, "ARCHIVED", "", 31)}, 31, false);
    snap = st.snapshot();
    CHECK(snap->flag("g") == nullptr && snap->flag_change_number() == 31);
}

SPLIT_TEST(storage_older_rule_based_segment_page_is_ignored) {
    InMemoryStorage st;
    st.UpdateRuleBasedSegments({Rbs("r", "ACTIVE", "s_new")}, 30, false);
    auto [referenced, changed] = st.UpdateRuleBasedSegments({Rbs("r", "ARCHIVED", "s_old")}, 20, false);
    CHECK(referenced.empty() && !changed);
    auto snap = st.snapshot();
    CHECK(snap->rule_based_segment("r") != nullptr);
    CHECK(snap->ReferencedSegmentNames() == NameSet{"s_new"});
    CHECK_EQ(snap->RuleBasedSegmentChangeNumber(), static_cast<std::int64_t>(30));
    // A page without `rbs` (or a spec 1.1 page) reports -1, which is applied as before.
    std::tie(referenced, changed) = st.UpdateRuleBasedSegments({}, -1, false);
    CHECK(!changed && st.snapshot()->rule_based_segment("r") != nullptr);
    CHECK_EQ(st.snapshot()->RuleBasedSegmentChangeNumber(), static_cast<std::int64_t>(-1));
}

SPLIT_TEST(storage_older_segment_put_or_delta_is_ignored) {
    InMemoryStorage st;
    st.PutSegment("s", {"k1", "k2"}, 10);
    CHECK(st.UpdateSegment("s", {"k3"}, {"k1"}, 20));
    // Delta 10 -> 15 finishing after 10 -> 20.
    CHECK(!st.UpdateSegment("s", {"k4"}, {"k2"}, 15));
    // A first fetch (since -1) that started before the other writer stored the segment.
    st.PutSegment("s", {"k9"}, 12);
    auto snap = st.snapshot();
    CHECK(snap->SegmentChangeNumber("s") == 20);
    CHECK(snap->SegmentContains("s", "k2") && snap->SegmentContains("s", "k3"));
    CHECK(!snap->SegmentContains("s", "k1") && !snap->SegmentContains("s", "k4") && !snap->SegmentContains("s", "k9"));
    // The same delta applied twice leaves the same keys.
    CHECK(!st.UpdateSegment("s", {"k3"}, {"k1"}, 20));
    st.PutSegment("s", {"k5"}, 25);
    snap = st.snapshot();
    CHECK(snap->SegmentChangeNumber("s") == 25 && snap->SegmentContains("s", "k5") &&
          !snap->SegmentContains("s", "k2"));
}

SPLIT_TEST(storage_local_kill_survives_older_responses) {
    InMemoryStorage st;
    st.UpdateFlags({MakeFlag("f", {}, "ACTIVE", "", 10)}, 10, false);
    CHECK(st.KillLocally("f", "x", 12));
    auto killed = [&] {
        const auto* f = st.snapshot()->flag("f");
        return f != nullptr && f->killed && f->default_treatment == "x" && f->change_number == 12;
    };
    // A response that started before the kill.
    st.UpdateFlags({MakeFlag("f", {}, "ACTIVE", "", 11)}, 11, false);
    CHECK(killed());
    // Newer or same global change number, but a definition older than the kill.
    for (const std::int64_t till : {12, 12, 13}) {
        auto [segs, changed] = st.UpdateFlags({MakeFlag("f", {}, "ACTIVE", "", 10)}, till, false);
        CHECK(changed.empty());
        CHECK(killed());
    }
    CHECK_EQ(st.snapshot()->flag_change_number(), static_cast<std::int64_t>(13));
    // An older kill does not replace a newer one.
    CHECK(!st.KillLocally("f", "y", 11));
    CHECK(killed());
    // A definition at or after the kill wins.
    st.UpdateFlags({MakeFlag("f", {}, "ACTIVE", "", 14)}, 14, false);
    const auto* f = st.snapshot()->flag("f");
    CHECK(f != nullptr && !f->killed && f->change_number == 14);
}

SPLIT_TEST(storage_clear_storage_accepts_a_lower_change_number) {
    InMemoryStorage st;
    st.UpdateFlags({MakeFlag("a", {}, "ACTIVE", "", 50)}, 50, false);
    st.UpdateRuleBasedSegments({Rbs("r", "ACTIVE", "s1")}, 50, false);
    CHECK(st.KillLocally("a", "x", 60));
    // Switching back to spec 1.3 rebuilds storage from the new source, whose numbers may be lower.
    auto [referenced, rbs_changed] = st.UpdateRuleBasedSegments({}, 5, true);
    CHECK(rbs_changed);
    auto [segs, changed] =
        st.UpdateFlags({MakeFlag("a", {}, "ACTIVE", "", 4), MakeFlag("b", {}, "ACTIVE", "", 5)}, 5, true);
    CHECK(changed == (NameSet{"a", "b"}));
    auto snap = st.snapshot();
    CHECK(snap->flag_change_number() == 5 && snap->RuleBasedSegmentChangeNumber() == 5);
    CHECK(snap->rule_based_segment("r") == nullptr);
    const auto* a = snap->flag("a");
    CHECK(a != nullptr && !a->killed && a->change_number == 4);
    // After the switch the guard applies from the new change number.
    st.UpdateFlags({MakeFlag("b", {}, "ARCHIVED", "", 3)}, 3, false);
    CHECK(st.snapshot()->flag("b") != nullptr);
}

SPLIT_TEST(storage_concurrent_writers_never_lower_change_numbers) {
    InMemoryStorage st;
    // Snapshot copies grow with the membership set; keep sanitizer work bounded.
    constexpr int kTop = 199;
    std::atomic<bool> start{false};
    auto write = [&](bool reversed) {
        while (!start.load()) std::this_thread::yield();
        for (int i = 0; i <= kTop; ++i) {
            const std::int64_t cn = reversed ? kTop - i : i;
            st.UpdateFlags({MakeFlag("f", {}, "ACTIVE", "", cn)}, cn, false);
            st.UpdateSegment("s", {"k" + std::to_string(cn)}, {}, cn);
        }
    };
    std::thread forward(write, false);
    std::thread backward(write, true);
    start = true;
    std::int64_t last_flag = -1;
    std::int64_t last_segment = -1;
    bool monotonic = true;
    for (int i = 0; i < 4000; ++i) {
        const auto snap = st.snapshot();
        const std::int64_t f = snap->flag_change_number();
        const std::int64_t s = snap->SegmentChangeNumber("s").value_or(-1);
        monotonic = monotonic && f >= last_flag && s >= last_segment;
        last_flag = f;
        last_segment = s;
    }
    forward.join();
    backward.join();
    CHECK(monotonic);
    const auto snap = st.snapshot();
    CHECK_EQ(snap->flag_change_number(), static_cast<std::int64_t>(kTop));
    CHECK(snap->SegmentChangeNumber("s") == kTop);
    const auto* f = snap->flag("f");
    CHECK(f != nullptr && f->change_number == kTop);
}

SPLIT_TEST(api_parses_bodies_with_serde_rules) {
    const auto c = ParseSplitChanges(R"({"ff":{"d":[{"name":"x"}],"s":1,"t":2}})");
    CHECK_EQ(c.ff.d.size(), static_cast<std::size_t>(1));
    CHECK(c.rbs.s == -1 && c.rbs.t == -1);
    bool threw = false;
    try {
        ParseSplitChanges(R"({"ff":{"d":[],"s":1}})");
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
    const auto old = ParseSplitChangesV11(R"({"splits":[],"since":-1,"till":3})");
    CHECK(old.ff.t == 3);
    const auto seg = ParseSegmentChanges(R"({"name":"s","added":["a"],"since":-1,"till":4})");
    CHECK(seg.added.size() == 1 && seg.removed.empty() && seg.till == 4);
}

// A large segment excluded from a rule-based segment is not a standard segment: it is not fetched.
SPLIT_TEST(storage_large_excluded_segment_is_not_a_referenced_standard_segment) {
    InMemoryStorage st;
    const auto segment = split::core::RuleBasedSegment::FromJson(
        Json{{"name", "r"},
             {"status", "ACTIVE"},
             {"changeNumber", 5},
             {"trafficTypeName", "user"},
             {"excluded",
              {{"keys", Json::array()},
               {"segments",
                Json::array({Json{{"name", "big"}, {"type", "large"}}, Json{{"name", "std"}, {"type", "standard"}}})}}},
             {"conditions", Json::array()}});
    st.UpdateRuleBasedSegments({segment}, 5, false);
    CHECK(st.snapshot()->ReferencedSegmentNames() == NameSet{"std"});
}
