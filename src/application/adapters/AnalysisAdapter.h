#pragma once

#include <optional>
#include <string>
#include <vector>

#include "../../adaptive/AdaptiveScheduler.h"
#include "../../classification/WorkloadClassification.h"
#include "../../execution/ExecutionResult.h"
#include "../../realtime/RealtimeTypes.h"
#include "../../scheduler/HybridSchedulerTypes.h"
#include "../../workload/Workload.h"
#include "../adapters/SchedulerAdapter.h"

namespace ahs {
namespace app {

/*
 * Phase 19 analysis orchestration boundary.
 *
 * Collects the existing Phase 1-18 analyzers into one coherent analysis
 * snapshot. No analysis mathematics live here; every result comes from an
 * existing analyzer.
 */
struct ExperimentAnalyses {
    // Workload classification (Phase 8).
    std::optional<WorkloadClassification> classification;

    // Utilization (Phase 7). `capacity` follows the engine core count.
    UtilizationResult utilization;

    // Single-CPU EDF / RM schedulability (Phase 7), always produced.
    AnalysisResult edf;
    AnalysisResult rm;

    // Exact fixed-priority response-time analysis (Phase 10).
    std::optional<ResponseTimeResult> responseTimes;

    // Global G-EDF analysis (Phase 17) + maximum per-task utilization.
    std::optional<AnalysisResult> gedf;
    std::optional<double> gedfMaxUtilization;

    // Hybrid decision/profile (Phase 12/13), when a hybrid-based mode ran.
    std::optional<HybridDecision> hybridDecision;
    std::optional<WorkloadProfile> hybridProfile;

    // Adaptive recommendation (Phase 9), when the adaptive mode ran.
    std::optional<SchedulingRecommendation> adaptiveRecommendation;

    // Deadline results over the actual execution (Phase 7).
    std::optional<OverallDeadlineResult> deadlines;

    // Phase 17 feasibility verdict, identical wording to the CLI.
    std::optional<std::string> feasibility;
};

class AnalysisAdapter {
public:
    /*
     * Run the analyses applicable to the plan. `result` is the actual
     * ExecutionResult when execution ran; pass nullptr when execution was
     * skipped (no deadline analysis is then produced).
     */
    [[nodiscard]] ExperimentAnalyses analyze(
        const Workload& workload,
        const SchedulerPlan& plan,
        const ExecutionResult* result) const;
};

} // namespace app
} // namespace ahs