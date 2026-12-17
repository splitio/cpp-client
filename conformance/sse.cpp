#include "cases.hpp"
#include "core/push.hpp"

namespace split_conformance {
namespace {

using namespace split::core;

Json OptionalJson(const std::optional<std::int64_t>& v) { return v ? Json(*v) : Json(nullptr); }

Json MakeDefinitionUpdate(const char* kind, const DefinitionUpdate& u, const Json& case_doc) {
    Json definition;
    try {
        const auto d = u.DecodeDefinition();
        definition = d ? *d : Json(nullptr);
    } catch (const ParseError& e) {
        return Json{{"exception", e.what()}};
    }
    std::optional<std::int64_t> storage;
    const auto it = case_doc.find("storageChangeNumber");
    if (it != case_doc.end() && it->is_number_integer()) storage = it->get<std::int64_t>();
    return Json{{"type", kind},
                {"changeNumber", u.change_number},
                {"previousChangeNumber", OptionalJson(u.previous_change_number)},
                {"compression", OptionalJson(u.compression)},
                {"definition", definition},
                {"instantUpdate", u.IsInstantUpdate(storage)}};
}

struct Normalize {
    const Json& case_doc;

    Json operator()(const AblyError& e) const {
        return Json{{"type", "ERROR"},
                    {"code", OptionalJson(e.code)},
                    {"statusCode", OptionalJson(e.status_code)},
                    {"shouldBeIgnored", e.ShouldBeIgnored()},
                    {"isRetryable", e.IsRetryable()}};
    }
    Json operator()(const Occupancy& o) const {
        return Json{{"type", "OCCUPANCY"}, {"channel", o.channel}, {"publishers", o.publishers}};
    }
    Json operator()(const Control& c) const {
        return Json{{"type", "CONTROL"}, {"controlType", ControlTypeName(c.control_type)}};
    }
    Json operator()(const SplitUpdate& u) const { return MakeDefinitionUpdate("SPLIT_UPDATE", u.update, case_doc); }
    Json operator()(const RuleBasedSegmentUpdate& u) const {
        return MakeDefinitionUpdate("RB_SEGMENT_UPDATE", u.update, case_doc);
    }
    Json operator()(const SplitKill& k) const {
        return Json{{"type", "SPLIT_KILL"},
                    {"changeNumber", k.change_number},
                    {"splitName", k.split_name},
                    {"defaultTreatment", k.default_treatment}};
    }
    // Client-side only; no shared fixture covers it.
    Json operator()(const MembershipUpdate& m) const {
        return Json{{"type", m.large ? "MEMBERSHIPS_LS_UPDATE" : "MEMBERSHIPS_MS_UPDATE"},
                    {"changeNumber", m.change_number}};
    }
    Json operator()(const SegmentUpdate& s) const {
        return Json{{"type", "SEGMENT_UPDATE"},
                    {"changeNumber", OptionalJson(s.change_number)},
                    {"segmentName", s.segment_name}};
    }
};

}  // namespace

std::vector<CaseResult> RunSse(const Json& doc) {
    std::vector<CaseResult> out;
    for (const Json& c : doc.value("cases", Json::array())) {
        const Json& raw = c.at("raw");
        Json actual;
        try {
            const auto n = ParseIncomingEvent(raw.value("event", std::string()), raw.value("data", std::string()));
            actual = n ? std::visit(Normalize{c}, *n) : Json{{"unexpected", "ignored message"}};
        } catch (const ParseError&) {
            actual = Json{{"parseError", true}};
        }
        out.push_back(CaseResult{c.value("id", std::string()), c.value("expected", Json()), std::move(actual)});
    }
    return out;
}

}  // namespace split_conformance
