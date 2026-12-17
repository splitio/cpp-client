// Executor for the `localhost` case kind. Case files are applied through the localhost parser
// and store; a `write` step replaces file contents and runs one refresh.

#include <chrono>
#include <optional>
#include <string>
#include <unordered_map>

#include "cases.hpp"
#include "core/error.hpp"
#include "core/evaluator.hpp"
#include "server_side/localhost_file.hpp"

namespace split_conformance {

using namespace split::core;

namespace {

const Json& Member(const Json& doc, const char* name) {
    static const Json null;
    if (!doc.is_object()) return null;
    const auto it = doc.find(name);
    return it == doc.end() ? null : *it;
}

std::string StringMember(const Json& doc, const char* name) {
    const Json& value = Member(doc, name);
    return value.is_string() ? value.get<std::string>() : std::string();
}

std::unordered_map<std::string, std::string> FilesOf(const Json& doc) {
    std::unordered_map<std::string, std::string> files;
    const Json& raw = Member(doc, "files");
    if (raw.is_object()) {
        for (auto it = raw.begin(); it != raw.end(); ++it) {
            files.emplace(it.key(), it->is_string() ? it->get<std::string>() : std::string());
        }
    }
    return files;
}

std::int64_t NowSecs() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// A first load stores the segment under the name inside the file; later loads apply the
// added and removed keys. A file older than storage is ignored.
void LoadSegment(LocalhostStore& store, const std::string& text) {
    SegmentFile file = ParseSegmentFile(text);
    const auto stored = store.SegmentChangeNumber(file.name);
    if (!stored) {
        store.PutSegment(file.name, file.added, file.till);
        return;
    }
    if (*stored > file.till && file.till != -1) return;
    store.UpdateSegment(file.name, file.added, file.removed, file.till);
}

// Loads the flag file, then the segment files it references and that are not stored yet.
void Synchronize(LocalhostStore& store, const std::unordered_map<std::string, std::string>& files,
                 const std::string& split_file) {
    const auto content = files.find(split_file);
    if (content == files.end()) return;
    const FlagFormat format = FormatFromPath(split_file);
    std::unordered_set<std::string> fresh;
    if (format == FlagFormat::kJson) {
        fresh = ApplyJson(store, ParseJsonDefinitions(content->second, NowSecs()));
    } else if (format == FlagFormat::kYaml) {
        ApplyStatic(store, ParseYamlDefinitions(content->second));
    } else {
        ApplyStatic(store, ParseLegacyDefinitions(content->second));
    }
    for (const auto& name : fresh) {
        const auto segment = files.find(name + ".json");
        if (segment != files.end()) LoadSegment(store, segment->second);
    }
}

// One refresh tick: definitions first, then every referenced segment.
void Refresh(LocalhostStore& store, const std::unordered_map<std::string, std::string>& files,
             const std::string& split_file) {
    Synchronize(store, files, split_file);
    for (const auto& name : store.ReferencedSegmentNames()) {
        const auto segment = files.find(name + ".json");
        if (segment != files.end()) LoadSegment(store, segment->second);
    }
}

Json RunCase(const Json& c) {
    auto files = FilesOf(c);
    const std::string split_file = StringMember(c, "splitFile");
    std::unordered_set<std::string> filter;
    const Json& sets = Member(c, "flagSets");
    if (sets.is_array()) {
        for (const auto& set : sets) {
            if (set.is_string()) filter.insert(set.get<std::string>());
        }
    }
    LocalhostStore store(std::move(filter));
    Synchronize(store, files, split_file);
    const LocalEvaluator evaluator;
    Json results = Json::array();
    for (const auto& step : Member(c, "steps")) {
        if (step.contains("write")) {
            for (auto it = step["write"].begin(); it != step["write"].end(); ++it) {
                files[it.key()] = it->is_string() ? it->get<std::string>() : std::string();
            }
        }
        // A write is its own step. The reference SDK refreshes before the next evaluations,
        // which also loads segments the rewritten definitions reference.
        if (step.contains("write") || step.contains("refresh")) Refresh(store, files, split_file);
        for (const auto& call : Member(step, "evaluate")) {
            const std::string key = StringMember(call, "key");
            const std::string flag = StringMember(call, "flag");
            const auto result = evaluator.Evaluate(store, key, std::nullopt, flag, nullptr);
            results.push_back(
                Json{{"treatment", result.treatment}, {"config", result.config ? Json(*result.config) : Json()}});
        }
    }
    return results;
}

}  // namespace

std::vector<CaseResult> RunLocalhost(const Json& doc) {
    std::vector<CaseResult> out;
    for (const auto& c : Member(doc, "cases")) {
        Json actual;
        try {
            actual = RunCase(c);
        } catch (const std::exception& e) {
            actual = Json{{"exception", e.what()}};
        }
        out.push_back(CaseResult{StringMember(c, "id"), Member(c, "expected"), std::move(actual)});
    }
    return out;
}

}  // namespace split_conformance
