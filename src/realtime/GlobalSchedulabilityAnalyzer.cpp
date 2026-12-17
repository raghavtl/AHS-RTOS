#include "GlobalSchedulabilityAnalyzer.h"

#include <algorithm>
#include <string>

namespace ahs {

AnalysisResult GlobalSchedulabilityAnalyzer::analyze(const Workload& workload,
                                                     std::size_t coreCount) const {
    // Zero processors cannot carry a workload; reject before any analysis.
    if (coreCount == 0) {
        AnalysisResult result;
        result.reason = "core count must be positive";
        return result;
    }

    const std::size_t count = workload.taskCount();
    if (count == 0) {
        AnalysisResult result;
        result.valid = true;
        result.status = SchedulabilityStatus::SCHEDULABLE;
        result.reason = "empty workload is trivially schedulable";
        return result;
    }

    const double m = static_cast<double>(coreCount);

    double total = 0.0;
    double maxUtilization = 0.0;
    bool implicitDeadlines = true;
    bool hasIoSuspensions = false;
    const Task* individuallyInfeasible = nullptr;

    for (const auto& task : workload) {
        const auto check = checkRealtimeTask(task);
        if (!check.valid) {
            AnalysisResult result;
            result.reason = "task " + std::to_string(task.getId()) +
                            " is invalid: " + check.reason;
            return result;
        }
        const double u = analyticalTaskUtilization(task);
        total += u;
        maxUtilization = std::max(maxUtilization, u);
        if (!hasImplicitDeadline(task)) {
            implicitDeadlines = false;
        }
        hasIoSuspensions = hasIoSuspensions || ioExecutionRequirement(task) > 0;
        const auto cpu = analyticalCpuBudget(task);
        if (!individuallyInfeasible &&
            (cpu > task.getPeriod() || exceedsIndividualDeadline(task))) {
            individuallyInfeasible = &task;
        }
    }

    AnalysisResult result;
    result.valid = true;
    result.utilization = total;
    result.bound = m - (m - 1.0) * maxUtilization;

    // Necessary condition: total utilization cannot exceed the aggregate
    // capacity of the processor set, regardless of the deadline model.
    if (total > m + kUtilizationTolerance) {
        result.status = SchedulabilityStatus::NOT_SCHEDULABLE;
        result.reason =
            "total utilization exceeds the aggregate capacity of " +
            std::to_string(coreCount) + " processors; no global policy can " +
            "schedule the workload";
        return result;
    }

    if (individuallyInfeasible) {
        result.status = SchedulabilityStatus::NOT_SCHEDULABLE;
        result.reason = "task " + std::to_string(individuallyInfeasible->getId()) +
            " exceeds its single-core capacity or minimum CPU plus I/O time exceeds its deadline";
        return result;
    }

    // The capacity bound is proven only for implicit-deadline periodic task
    // sets. It must not be applied to any other deadline model.
    if (hasIoSuspensions) {
        result.status = SchedulabilityStatus::NOT_PROVEN;
        result.reason = "CPU-only schedulability bounds do not cover I/O suspensions";
        return result;
    }
    if (!implicitDeadlines) {
        result.status = SchedulabilityStatus::NOT_PROVEN;
        result.reason =
            "non-implicit deadlines: the G-EDF capacity bound is not a "
            "sufficient test for this deadline model";
        return result;
    }

    // Sufficient G-EDF capacity bound: U <= m - (m - 1) * u_max.
    if (total <= result.bound + kUtilizationTolerance) {
        result.status = SchedulabilityStatus::SCHEDULABLE;
        result.reason =
            "total utilization satisfies the G-EDF capacity bound";
        return result;
    }

    // U <= m holds but the sufficient bound does not; G-EDF may still
    // schedule the workload, so the verdict is NOT_PROVEN.
    result.status = SchedulabilityStatus::NOT_PROVEN;
    result.reason =
        "total utilization is within aggregate capacity but exceeds the "
        "G-EDF capacity bound; schedulability is not proven";
    return result;
}

} // namespace ahs
