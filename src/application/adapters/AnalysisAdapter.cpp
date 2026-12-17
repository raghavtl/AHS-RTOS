#include "AnalysisAdapter.h"

#include <algorithm>

#include "../../classification/WorkloadClassifier.h"
#include "../../realtime/DeadlineAnalyzer.h"
#include "../../realtime/GlobalSchedulabilityAnalyzer.h"
#include "../../realtime/RMAnalyzer.h"
#include "../../realtime/SchedulabilityAnalyzer.h"
#include "../../realtime/UtilizationAnalyzer.h"

namespace ahs {
namespace app {

namespace {

// Phase 17 feasibility verdict, identical wording to the CLI (main.cpp
// feasibilityVerdict).
std::string feasibilityVerdict(const AnalysisResult& analysis,
                               const OverallDeadlineResult& deadlines) {
    if (analysis.status == SchedulabilityStatus::SCHEDULABLE) {
        return deadlines.allDeadlinesMet ? "VERIFIED" : "DISCREPANCY";
    }
    if (analysis.status == SchedulabilityStatus::NOT_SCHEDULABLE) {
        return deadlines.allDeadlinesMet ? "CONSISTENT" : "VERIFIED";
    }
    if (analysis.status == SchedulabilityStatus::NOT_PROVEN) {
        return "CONSISTENT";
    }
    return "NOT_APPLICABLE";
}

} // namespace

ExperimentAnalyses AnalysisAdapter::analyze(const Workload& workload,
                                            const SchedulerPlan& plan) const {
    ExperimentAnalyses analyses;

    const SchedulabilityAnalyzer schedulability;
    analyses.edf = schedulability.analyze(workload, RealtimePolicy::EDF);
    analyses.rm = schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC);

    const RMAnalyzer rmAnalyzer;
    analyses.responseTimes = rmAnalyzer.analyzeResponseTimes(workload);

    const UtilizationAnalyzer utilization(
        static_cast<double>(plan.coreCount));
    analyses.utilization = utilization.analyze(workload);

    const WorkloadClassifier classifier;
    const WorkloadClassification classification = classifier.classify(workload, plan.coreCount);
    if (classification.valid) {
        analyses.classification = classification;
    }

    switch (plan.id) {
        case SchedulerId::ADAPTIVE:
            analyses.adaptiveRecommendation = plan.recommendation;
            break;
        case SchedulerId::HYBRID:
        case SchedulerId::PHASE13:
        case SchedulerId::PHASE14:
        case SchedulerId::PHASE15:
            analyses.hybridDecision = plan.hybridDecision;
            analyses.hybridProfile = plan.hybridProfile;
            break;
        case SchedulerId::PHASE17: {
            const GlobalSchedulabilityAnalyzer globalAnalyzer;
            analyses.gedf = globalAnalyzer.analyze(workload, plan.coreCount);
            if (analyses.gedf->valid) {
                double maxUtilization = 0.0;
                for (const auto& task : workload) {
                    maxUtilization = std::max(maxUtilization, analyticalTaskUtilization(task));
                }
                analyses.gedfMaxUtilization = maxUtilization;
            }
            break;
        }
        default:
            break;
    }

    return analyses;
}

void AnalysisAdapter::measureDeadlines(const Workload& workload, const ExecutionResult& result,
                                       ExperimentAnalyses& analyses) const {
    analyses.deadlines = DeadlineAnalyzer{}.analyze(workload, result);
    if (analyses.gedf) {
        analyses.feasibility = feasibilityVerdict(*analyses.gedf, *analyses.deadlines);
    }
}

} // namespace app
} // namespace ahs
