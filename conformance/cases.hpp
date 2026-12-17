#ifndef SPLIT_CONFORMANCE_CASES_HPP_
#define SPLIT_CONFORMANCE_CASES_HPP_

#include <string>
#include <vector>

#include "core/json.hpp"

namespace split_conformance {

using split::core::Json;

struct CaseResult {
    std::string id;
    Json expected;
    Json actual;
};

// Executors, one per case kind. Each returns (id, expected, actual) for every case in a document.
std::vector<CaseResult> RunEvaluation(const Json& doc);
std::vector<CaseResult> RunValidation(const Json& doc);
std::vector<CaseResult> RunImpressions(const Json& doc);
std::vector<CaseResult> RunLocalhost(const Json& doc);
std::vector<CaseResult> RunSse(const Json& doc);

}  // namespace split_conformance

#endif
