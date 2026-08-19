#include "ResultAdapter.h"

#include <ostream>

namespace ahs {
namespace app {

ahs::experiment::JsonExperimentData
ResultAdapter::toJsonExperimentData(const ExperimentResult& result) const {
    ahs::experiment::JsonExperimentData data;
    data.run.mode = result.jsonRunMode;
    data.run.scheduler = result.jsonRunScheduler;
    data.run.coreCount = result.coreCount;
    data.run.quantum = result.jsonRunQuantum;
    data.workloadSource = result.workloadSource;

    data.hybridValid = result.jsonHybridValid;
    if (result.jsonHybridValid) {
        data.profile = result.jsonProfile;
        data.decision = result.jsonDecision;
    } else if (!result.jsonHybridError.empty()) {
        data.hybridError = result.jsonHybridError;
    }
    data.classification = result.jsonClassification;
    data.recommendation = result.jsonRecommendation;

    data.edfAnalysis = result.analyses.edf;
    data.rmAnalysis = result.analyses.rm;
    data.gedfAnalysis = result.analyses.gedf;
    data.gedfMaxUtilization = result.analyses.gedfMaxUtilization;

    data.executionSkipped = result.jsonExecutionSkipped;
    data.executionSkipReason = result.jsonExecutionSkipReason;
    data.feasibilityResult = result.jsonFeasibility;
    return data;
}

bool ResultAdapter::writePhase18Json(const ExperimentResult& result,
                                     std::ostream& out,
                                     const std::string& experimentId) const {
    if (!result.jsonSerializable()) {
        return false;
    }
    ahs::experiment::JsonExperimentData data = toJsonExperimentData(result);
    data.experimentId = experimentId;
    const ahs::ExecutionResult execution =
        result.engineResult.value_or(ahs::ExecutionResult{});
    ahs::experiment::writeExperimentJson(out, *result.workloadSnapshot,
                                         execution, data);
    return true;
}

} // namespace app
} // namespace ahs