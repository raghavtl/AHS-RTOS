#include "ExperimentService.h"

#include <memory>
#include <set>
#include <stdexcept>
#include <utility>

#include "ExperimentValidator.h"
#include "SchedulerNames.h"
#include "adapters/AnalysisAdapter.h"
#include "adapters/ExecutionAdapter.h"
#include "adapters/SchedulerAdapter.h"
#include "adapters/WorkloadAdapter.h"
#include "../realtime/RealtimeTypes.h"
#include "../adaptive/AdaptiveScheduler.h"
#include "../classification/WorkloadClassifier.h"

namespace ahs {
namespace app {

namespace {

// Trace-derived observability counts, read from the authoritative engine
// trace with the exact same derivation the Phase 18 writer uses.
struct TraceObservability {
    std::vector<int> tasksPerCore;
    std::vector<int> contextSwitchesPerCore;
    std::vector<int> preemptionsPerCore;
};

TraceObservability deriveTraceObservability(
    const ExecutionResult& result, std::size_t coreCount) {
    TraceObservability obs;
    obs.tasksPerCore.assign(coreCount, 0);
    obs.contextSwitchesPerCore.assign(coreCount, 0);
    obs.preemptionsPerCore.assign(coreCount, 0);
    std::vector<std::set<int>> seen(coreCount);
    for (const TraceEvent& event : result.trace()) {
        if (!event.coreId.has_value()) {
            continue;
        }
        const std::size_t coreId = static_cast<std::size_t>(*event.coreId);
        if (coreId >= coreCount) {
            continue;
        }
        if (event.type == EventType::CPU_STARTED) {
            obs.contextSwitchesPerCore[coreId]++;
            if (event.taskId.has_value() &&
                seen[coreId].insert(*event.taskId).second) {
                obs.tasksPerCore[coreId]++;
            }
        } else if (event.type == EventType::PREEMPTED) {
            obs.preemptionsPerCore[coreId]++;
        }
    }
    return obs;
}

long long phaseDemand(const Workload& workload, PhaseType type) {
    long long total = 0;
    for (const Task& task : workload.tasks()) {
        for (const Phase& phase : task.getPhases()) {
            if (phase.type == type) {
                total += phase.duration;
            }
        }
    }
    return total;
}

void fillRequestEcho(ExperimentResult& result,
                     const ExperimentRequest& request) {
    result.scheduler = request.scheduler;
    result.coreCount = request.coreCount;
    result.experimentName = request.experimentName;
    result.description = request.description;
}

} // namespace

ExperimentResult ExperimentService::run(
    const ExperimentRequest& request, bool classifyOnly) const {
    ExperimentResult result;
    fillRequestEcho(result, request);

    const ExperimentValidator validator;
    const ValidationReport report = validator.validate(request);
    if (!report.valid) {
        result.status = ExperimentResult::Status::VALIDATION_FAILED;
        result.errors = report.errors;
        return result;
    }

    // ------------------------------------------------------------------
    // Workload preparation
    // ------------------------------------------------------------------
    const WorkloadAdapter workloadAdapter;
    WorkloadAdapter::LoadResult load;
    try {
        load = workloadAdapter.resolve(request.workload);
    } catch (const std::exception& error) {
        result.status = ExperimentResult::Status::WORKLOAD_FAILED;
        result.errors.push_back(makeError(
            ErrorCategory::Workload, "workload_preparation_failed",
            "The workload could not be prepared.", "workload", std::nullopt,
            "", error.what()));
        return result;
    }
    if (load.failed) {
        result.status = ExperimentResult::Status::WORKLOAD_FAILED;
        result.errors.push_back(load.error);
        return result;
    }

    result.workloadSource =
        request.workload.file.value_or(
            request.workload.tasks.empty() ? "inline(empty)" : "inline");
    auto workloadSnapshot = std::make_shared<Workload>(std::move(load.workload));
    const Workload& workload = *workloadSnapshot;

    result.taskCount = workload.taskCount();
    result.cpuDemand = phaseDemand(workload, PhaseType::CPU);
    result.ioDemand = phaseDemand(workload, PhaseType::IO);
    result.jsonClassification = WorkloadClassifier{}.classify(workload, request.coreCount);
    result.workloadSnapshot = workloadSnapshot;
    if (classifyOnly) {
        result.status = ExperimentResult::Status::SUCCESS;
        result.jsonRunMode = "classification";
        result.jsonExecutionSkipped = true;
        result.jsonExecutionSkipReason = "Workload classification only";
        return result;
    }

    // ------------------------------------------------------------------
    // Scheduler plan resolution
    // ------------------------------------------------------------------
    const SchedulerAdapter schedulerAdapter;
    SchedulerPlan plan;
    try {
        plan = schedulerAdapter.build(workload, request);
    } catch (const std::exception& error) {
        result.status = ExperimentResult::Status::FAILED;
        result.errors.push_back(makeError(
            ErrorCategory::Scheduler, "scheduler_plan_failed",
            "The scheduler plan could not be resolved.", "scheduler",
            std::nullopt, request.scheduler, error.what()));
        return result;
    }

    result.resolvedScheduler =
        plan.hybridBased ? "Hybrid"
        : (plan.id == SchedulerId::PHASE16 || plan.id == SchedulerId::PHASE17)
            ? "G-EDF"
            : (plan.recommendation.has_value()
                   ? plan.recommendation->schedulerKey()
                   : plan.requestedName);
    result.quantum = plan.quantum;

    // Standardize runtime identifiers for 100% terminal parity
    result.jsonRunMode = apiSchedulerId(plan.requestedName);
    result.jsonRunScheduler = result.resolvedScheduler;
    result.jsonRunQuantum = plan.quantum;
    result.jsonHybridValid = plan.hybridDecision.has_value();
    result.jsonHybridError = plan.hybridError;
    result.jsonProfile = plan.hybridProfile;
    result.jsonDecision = plan.hybridDecision;
    result.jsonRecommendation = plan.recommendation;

    const AnalysisAdapter analysisAdapter;
    result.analyses = analysisAdapter.analyze(workload, plan);

    // ------------------------------------------------------------------
    // Core Engine Execution
    // ------------------------------------------------------------------
    ExecutionResult engineResult;
    const ExecutionAdapter executionAdapter;
    try {
        result.executed = executionAdapter.run(
            workload, std::move(plan.scheduler), plan.coreCount,
            plan.adaptiveBalancing, plan.globalScheduling, engineResult);
    } catch (const std::overflow_error& error) {
        result.status = ExperimentResult::Status::VALIDATION_FAILED;
        result.errors.push_back(makeError(ErrorCategory::Validation,
            "simulation_range_exceeded", error.what(), "workload"));
        return result;
    } catch (const std::length_error& error) {
        result.status = ExperimentResult::Status::VALIDATION_FAILED;
        result.errors.push_back(makeError(ErrorCategory::Validation,
            "simulation_event_limit_exceeded", error.what(), "workload"));
        return result;
    }

    if (!result.executed) {
        result.skipReason = plan.skipReason;
        result.jsonExecutionSkipped = true;
        result.jsonExecutionSkipReason = plan.skipReason;
        result.status = ExperimentResult::Status::SUCCESS;
    } else {
        result.engineResult = engineResult;
        result.allCompleted = engineResult.allCompleted();
        result.totalTime = engineResult.totalTime();
        result.busyTime = engineResult.cpuBusyTime();
        result.idleTime = engineResult.cpuIdleTime();
        result.capacityUtilization =
            engineResult.overallCapacityUtilization();
        result.perCore = engineResult.perCoreMetrics();
        for (std::size_t i = 0; i < workload.taskCount(); ++i) {
            const auto completion =
                engineResult.completionTime(workload[i].getId());
            if (completion.has_value()) {
                result.completions[workload[i].getId()] = *completion;
            }
        }
        result.totalMigrations = engineResult.totalMigrations();
        result.totalSteals = engineResult.totalSteals();
        result.globalQueueMaxLength = engineResult.readyQueueMaxLength();
        result.globalQueueTotalEnqueues =
            engineResult.readyQueueTotalEnqueues();

        // Capture exact core telemetry for master-grade web visualizations
        const TraceObservability obs =
            deriveTraceObservability(engineResult, plan.coreCount);
        result.tasksPerCore = std::move(obs.tasksPerCore);
        result.contextSwitchesPerCore = std::move(obs.contextSwitchesPerCore);
        result.preemptionsPerCore = std::move(obs.preemptionsPerCore);
        result.status = ExperimentResult::Status::SUCCESS;
    }

    // ------------------------------------------------------------------
    // Analysis & Realtime Feasibility Assessment
    // ------------------------------------------------------------------
    if (result.executed) {
        analysisAdapter.measureDeadlines(workload, engineResult, result.analyses);
    }
    if (result.analyses.utilization.valid) {
        result.utilization = result.analyses.utilization.totalUtilization;
    }
    result.jsonFeasibility = result.analyses.feasibility;

    return result;
}

} // namespace app
} // namespace ahs
