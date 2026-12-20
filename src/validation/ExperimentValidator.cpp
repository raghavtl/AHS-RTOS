#include "ExperimentValidator.h"
#include "../reproducibility/ExperimentCanonical.h"
#include "../reproducibility/SoftwareIdentity.h"
#include "../realtime/DeadlineAnalyzer.h"
#include "../realtime/UtilizationAnalyzer.h"
#include "../application/SchedulerNames.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <map>

namespace ahs {
namespace validation {

using namespace ahs::app;

static bool isValidScheduler(const std::string& id) {
    return ahs::app::parseSchedulerId(id).has_value();
}

// Independent utilization calculation (not calling same analyzer code path? We'll recompute manually)
static double independentUtilization(const Workload& workload) {
    double total = 0.0;
    for (auto& task : workload.tasks()) {
        // Check period validity
        if (task.getPeriod() <= 0) return -1;
        long long cpu = 0;
        for (auto& ph : task.getPhases()) if (ph.type == PhaseType::CPU) cpu += ph.duration;
        total += (double)cpu / (double)task.getPeriod();
    }
    return total;
}

// Independent busy time sum
static int independentBusySum(const ahs::app::ExperimentResult& result) {
    int sum = 0;
    for (auto& pc : result.perCore) sum += pc.busyTime;
    return sum;
}
static int independentIdleSum(const ahs::app::ExperimentResult& result) {
    int sum = 0;
    for (auto& pc : result.perCore) sum += pc.idleTime;
    return sum;
}

ValidationReport ExperimentValidator::validate(const ahs::app::ExperimentRequest& request,
                                               const Workload& workload,
                                               const ahs::app::ExperimentResult& result) {
    ValidationReport report;
    // Required field checks
    if (result.taskCount != workload.taskCount()) {
        report.addError("taskCount mismatch: result " + std::to_string(result.taskCount) + " vs workload " + std::to_string(workload.taskCount()));
    }
    if (result.coreCount != request.coreCount) {
        report.addError("coreCount mismatch: result " + std::to_string(result.coreCount) + " vs request " + std::to_string(request.coreCount));
    }
    if (result.scheduler != request.scheduler) {
        // Scheduler may be normalized? Allow apiSchedulerId equivalence
        std::string reqNorm = ahs::app::apiSchedulerId(request.scheduler);
        std::string resNorm = ahs::app::apiSchedulerId(result.scheduler);
        if (reqNorm != resNorm) report.addError("scheduler mismatch: result " + result.scheduler + " vs request " + request.scheduler);
    }
    if (!isValidScheduler(result.scheduler)) {
        report.addError("invalid scheduler in result: " + result.scheduler);
    }
    // Include base validation
    auto base = validate(result);
    for (auto& e : base.errors) report.addError(e);
    for (auto& w : base.warnings) report.addWarning(w);

    // Workload vs result traceability: ensure every workload task id appears in completions if executed and vice versa
    std::set<int> workloadIds;
    for (auto& t : workload.tasks()) workloadIds.insert(t.getId());
    std::set<int> completionIds;
    for (auto& kv : result.completions) completionIds.insert(kv.first);
    // If executed and allCompleted, completions should equal workloadIds
    if (result.executed && result.allCompleted) {
        if (workloadIds != completionIds) {
            report.addError("completion ids mismatch for allCompleted");
        }
    }
    // If workload hash via canonical should match identity? Not checked here; manifest does.

    // Cross-validation: independent busy/idle sum
    int busySum = independentBusySum(result);
    if (busySum != result.busyTime) {
        report.addError("busyTime mismatch: sum perCore " + std::to_string(busySum) + " vs busyTime " + std::to_string(result.busyTime));
    }
    int idleSum = independentIdleSum(result);
    if (idleSum != result.idleTime) {
        report.addError("idleTime mismatch: sum perCore " + std::to_string(idleSum) + " vs idleTime " + std::to_string(result.idleTime));
    }
    // Utilization cross-check
    if (result.utilization.has_value() && workload.taskCount() > 0) {
        double indU = independentUtilization(workload);
        if (indU >= 0 && std::fabs(indU - *result.utilization) > 1e-9) {
            report.addError("utilization mismatch: independent " + std::to_string(indU) + " vs result " + std::to_string(*result.utilization));
        }
    }
    // Deadline cross-check via independent analyzer (recompute deadlines)
    if (result.analyses.deadlines.has_value() && result.engineResult.has_value()) {
        // Independent deadline check: for each task, met if completion <= deadline
        std::set<int> deadlineIds;
        for (const auto& assessment : result.analyses.deadlines->taskResults) {
            const auto task = std::find_if(workload.begin(), workload.end(), [&](const Task& t) {
                return t.getId() == assessment.taskId && t.getDeadline() > 0;
            });
            if (task == workload.end() || !deadlineIds.insert(assessment.taskId).second) {
                report.addError("unexpected or duplicate assessed deadline task ID");
                continue;
            }
            const auto deadline = absoluteDeadline(*task);
            const auto completion = result.completions.find(assessment.taskId);
            const bool completed = completion != result.completions.end();
            const bool met = completed && completion->second <= deadline;
            if (assessment.deadline != deadline || assessment.metDeadline != met ||
                assessment.completed != completed ||
                (completed && assessment.completionTime != completion->second)) {
                report.addError("deadline assessment mismatch for task " +
                                std::to_string(assessment.taskId));
            }
        }
        const auto expectedDeadlines = std::count_if(workload.begin(), workload.end(),
            [](const Task& task) { return task.getDeadline() > 0; });
        if (deadlineIds.size() != static_cast<std::size_t>(expectedDeadlines)) {
            report.addError("missing assessed deadline task");
        }
        int actualMissed = 0;
        for (auto& dr : result.analyses.deadlines->taskResults) if (!dr.metDeadline) actualMissed++;
        if (actualMissed != (int)result.analyses.deadlines->missedCount) {
            report.addError("missedCount mismatch");
        }
    }

    // Task IDs traceability: ensure no duplicate ids in workload
    std::set<int> seen;
    for (auto& t : workload.tasks()) {
        if (!seen.insert(t.getId()).second) report.addError("duplicate task id in workload: " + std::to_string(t.getId()));
    }

    // Core count bounds
    if (result.coreCount < 1 || result.coreCount > 64) {
        report.addError("coreCount out of bounds");
    }

    // CPU/IO accounting independent
    long long cpuDemand = 0, ioDemand = 0;
    for (auto& task : workload.tasks()) {
        for (auto& ph : task.getPhases()) {
            if (ph.type == PhaseType::CPU) cpuDemand += ph.duration;
            else ioDemand += ph.duration;
        }
    }
    if (cpuDemand != result.cpuDemand) report.addError("cpuDemand mismatch: workload " + std::to_string(cpuDemand) + " vs result " + std::to_string(result.cpuDemand));
    if (ioDemand != result.ioDemand) report.addError("ioDemand mismatch");

    return report;
}

ValidationReport ExperimentValidator::validate(const ahs::app::ExperimentResult& result) {
    ValidationReport report;
    // Status checks
    if (result.status == ExperimentResult::Status::SUCCESS) {
        if (result.errors.size() != 0) report.addWarning("SUCCESS status but errors present");
    }
    // Executed vs skipped
    if (result.executed) {
        if (result.totalTime < 0) report.addError("totalTime negative");
        if (result.busyTime < 0 || result.idleTime < 0) report.addError("busy/idle negative");
        if (result.perCore.size() != result.coreCount) {
            report.addError("perCore size " + std::to_string(result.perCore.size()) + " != coreCount " + std::to_string(result.coreCount));
        }
        for (size_t i = 0; i < result.perCore.size(); ++i) {
            auto& pc = result.perCore[i];
            if (pc.busyTime + pc.idleTime != result.totalTime) {
                report.addError("core " + std::to_string(i) + " busy+idle != totalTime");
            }
            double expectedUtil = result.totalTime > 0 ? (double)pc.busyTime / (double)result.totalTime : 0.0;
            if (std::fabs(pc.utilization - expectedUtil) > 1e-9) {
                report.addError("core " + std::to_string(i) + " utilization mismatch");
            }
            if (pc.busyTime < 0 || pc.idleTime < 0) report.addError("core " + std::to_string(i) + " negative busy/idle");
        }
        // Capacity utilization independent: busy / (total * cores)
        if (result.coreCount > 0 && result.totalTime > 0) {
            double expectedCap = (double)result.busyTime / (double)(result.totalTime * (int)result.coreCount);
            if (std::fabs(expectedCap - result.capacityUtilization) > 1e-9) {
                report.addError("capacityUtilization mismatch: expected " + std::to_string(expectedCap) + " vs " + std::to_string(result.capacityUtilization));
            }
            if (result.capacityUtilization < -1e-9 || result.capacityUtilization > 1.0+1e-9) report.addError("capacityUtilization out of [0,1]");
        }
        // Completions: must be within totalTime and positive
        for (auto& kv : result.completions) {
            if (kv.second < 0 || kv.second > result.totalTime) {
                // For tasks with deadlines beyond totalTime? Actually completion should be <= totalTime if allCompleted? But totalTime is simulation end, so completion <= totalTime
                // Allow equality
                if (kv.second > result.totalTime) report.addError("completion time > totalTime for task " + std::to_string(kv.first));
            }
        }
        // Deadline consistency
        if (result.analyses.deadlines.has_value()) {
            if (result.analyses.deadlines->taskResults.size() > result.taskCount) {
                report.addError("deadline taskResults exceeds task count");
            }
        }
    } else {
        if (result.skipReason.empty()) report.addError("skipped execution without reason");
    }
    // Scheduler valid
    if (!result.scheduler.empty() && !isValidScheduler(result.scheduler)) {
        report.addError("invalid scheduler: " + result.scheduler);
    }
    return report;
}

ValidationReport ExperimentValidator::validateManifest(const reproducibility::ExperimentManifest& manifest,
                                                       const ahs::app::ExperimentResult& result) {
    ValidationReport report;
    // Traceability: manifest workloadHash vs canonical workload hash
    // We can't recompute without request; but check that manifest's resultHash matches computed from result
    std::string computed = reproducibility::ManifestBuilder::computeResultHash(result);
    if (computed != manifest.resultHash) {
        report.addError("resultHash mismatch: manifest " + manifest.resultHash + " vs computed " + computed);
    }
    if (manifest.workloadHash != manifest.identity.workloadHash) {
        report.addError("workloadHash mismatch between manifest and identity");
    }
    std::string canonicalHash = reproducibility::ExperimentCanonical::hash(manifest.canonicalRequest);
    if (canonicalHash != manifest.identity.configHash) {
        report.addError("configHash mismatch: canonical hash " + canonicalHash + " vs identity " + manifest.identity.configHash);
    }
    // Check software identity not empty
    if (manifest.software.projectVersion.empty()) report.addWarning("missing projectVersion");
    // Check completions match
    if (manifest.completions != result.completions) {
        report.addError("manifest completions != result completions");
    }
    // Include base validation
    auto base = validate(result);
    for (auto& e : base.errors) report.addError(e);
    for (auto& w : base.warnings) report.addWarning(w);
    return report;
}

} // namespace validation
} // namespace ahs
