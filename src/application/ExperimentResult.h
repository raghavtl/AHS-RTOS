#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../adaptive/SchedulingRecommendation.h"
#include "../classification/WorkloadClassification.h"
#include "../execution/ExecutionResult.h"
#include "../realtime/RealtimeTypes.h"
#include "../scheduler/HybridSchedulerTypes.h"
#include "../workload/Workload.h"
#include "ExperimentErrors.h"
#include "adapters/AnalysisAdapter.h"

namespace ahs {
namespace app {

/*
 * Phase 19 experiment result.
 *
 * One immutable-by-convention snapshot of a complete experiment: what was
 * requested, what was validated, which scheduler resolved, which analyses
 * were performed, what actually executed, and the structured errors (if
 * any). Values are populated once by the ExperimentService and never
 * mutated afterwards. No pointer, address, or timestamp-derived value is
 * part of the result, so identical requests produce identical results.
 */
struct ExperimentResult {
    enum class Status {
        SUCCESS,          // validated, executed (or deterministically skipped)
        VALIDATION_FAILED, // request rejected before any engine call
        WORKLOAD_FAILED,   // workload could not be prepared
        FAILED,            // engine/analysis failure propagated
    };

    // ------------------------------------------------------------------
    // Outcome
    // ------------------------------------------------------------------
    Status status = Status::FAILED;
    std::vector<ExperimentError> errors;

    // ------------------------------------------------------------------
    // Request echo
    // ------------------------------------------------------------------
    std::string scheduler;
    std::size_t coreCount = 1;
    std::string workloadSource;  // file path, or "inline" / "inline(empty)"
    std::string experimentName;
    std::string description;

    // ------------------------------------------------------------------
    // Resolved configuration
    // ------------------------------------------------------------------
    std::string resolvedScheduler;  // actual engine scheduler identity
    int quantum = 0;                // engine quantum of the resolved scheduler

    // ------------------------------------------------------------------
    // Workload summary (authoritative engine workload)
    // ------------------------------------------------------------------
    std::size_t taskCount = 0;
    long long cpuDemand = 0;
    long long ioDemand = 0;
    std::optional<double> utilization;

    // ------------------------------------------------------------------
    // Analyses (existing analyzers only)
    // ------------------------------------------------------------------
    ExperimentAnalyses analyses;

    // ------------------------------------------------------------------
    // Execution (authoritative ExecutionResult snapshot)
    // ------------------------------------------------------------------
    bool executed = false;
    std::string skipReason;         // when execution was skipped
    bool allCompleted = false;
    int totalTime = 0;
    int busyTime = 0;
    int idleTime = 0;
    double capacityUtilization = 0.0;
    std::vector<CoreExecutionMetrics> perCore;
    std::map<int, int> completions;  // task id -> completion time
    int totalMigrations = 0;
    int totalSteals = 0;
    int globalQueueMaxLength = 0;
    int globalQueueTotalEnqueues = 0;
    // Trace-derived observability counts (same derivation as Phase 18):
    // distinct tasks dispatched per core, CPU dispatches per core, and
    // preemptions per core, read from the authoritative engine trace.
    std::vector<int> tasksPerCore;
    std::vector<int> contextSwitchesPerCore;
    std::vector<int> preemptionsPerCore;

    // ------------------------------------------------------------------
    // Determinism metadata
    // ------------------------------------------------------------------
    std::string program = "AHS-RTOS";
    std::string application = "experiment-service";
    std::string applicationVersion = "19";

    // ------------------------------------------------------------------
    // Phase 18 adapter retention (internal; used by ResultAdapter to
    // serialize through the existing Phase 18 writer).
    // ------------------------------------------------------------------
    std::shared_ptr<const Workload> workloadSnapshot;
    std::optional<ExecutionResult> engineResult;
    std::string jsonRunMode;
    std::string jsonRunScheduler;
    long long jsonRunQuantum = 0;
    bool jsonHybridValid = false;
    std::string jsonHybridError;
    std::optional<WorkloadProfile> jsonProfile;
    std::optional<HybridDecision> jsonDecision;
    std::optional<WorkloadClassification> jsonClassification;
    std::optional<SchedulingRecommendation> jsonRecommendation;
    bool jsonExecutionSkipped = false;
    std::string jsonExecutionSkipReason;
    std::optional<std::string> jsonFeasibility;

    // True when the request reached a usable workload (used by the result
    // adapter to decide whether a JSON document can be produced).
    [[nodiscard]] bool jsonSerializable() const noexcept {
        return workloadSnapshot != nullptr;
    }
};

} // namespace app
} // namespace ahs