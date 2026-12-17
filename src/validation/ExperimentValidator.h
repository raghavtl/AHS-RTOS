#pragma once
#include "../application/ExperimentRequest.h"
#include "../application/ExperimentResult.h"
#include "../workload/Workload.h"
#include "../reproducibility/ExperimentManifest.h"
#include <string>
#include <vector>

namespace ahs {
namespace api { class JsonValue; }
namespace validation {

struct ValidationReport {
    bool valid = true;
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    void addError(const std::string& e) { valid = false; errors.push_back(e); }
    void addWarning(const std::string& w) { warnings.push_back(w); }
};

class ExperimentValidator {
public:
    static ValidationReport validateDocument(const api::JsonValue& document);
    // Validates a produced ExperimentResult against its originating request and the resolved workload.
    // Performs required field checks, consistency, internal invariants, cross-validation independent calculations.
    static ValidationReport validate(const ahs::app::ExperimentRequest& request,
                                     const Workload& workload,
                                     const ahs::app::ExperimentResult& result);
    // Validates a result in isolation (without request) – checks internal consistency only.
    static ValidationReport validate(const ahs::app::ExperimentResult& result);
    // Validates a manifest's traceability
    static ValidationReport validateManifest(const ahs::reproducibility::ExperimentManifest& manifest,
                                             const ahs::app::ExperimentResult& result);
};

} // namespace validation
} // namespace ahs
