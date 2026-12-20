#include "EDFAnalyzer.h"

#include <string>

namespace ahs {

AnalysisResult EDFAnalyzer::analyze(const Workload& workload) const {
    AnalysisResult result;
    const std::size_t count = workload.taskCount();

    if (count == 0) {
        result.valid = true;
        result.status = SchedulabilityStatus::SCHEDULABLE;
        result.utilization = 0.0;
        result.reason = "empty workload is trivially schedulable";
        return result;
    }

    double total = 0.0;
    bool implicitDeadlines = true;

    for (const auto& task : workload) {
        const auto check = checkRealtimeTask(task);
        if (!check.valid) {
            result.reason = "task " + std::to_string(task.getId()) +
                            " is invalid: " + check.reason;
            return result;
        }
        total += taskUtilization(task);
        if (!hasImplicitDeadline(task)) {
            implicitDeadlines = false;
        }
    }

    result.valid = true;
    result.utilization = total;
    result.bound = kSingleCpuCapacity;

    // U > 1 violates a necessary condition of every single-CPU policy.
    if (total > kSingleCpuCapacity + kUtilizationTolerance) {
        result.status = SchedulabilityStatus::NOT_SCHEDULABLE;
        result.reason =
            "total utilization exceeds single-CPU capacity; "
            "no real-time policy can schedule the workload";
        return result;
    }

    // The exact EDF test U <= 1 requires implicit deadlines.
    if (!implicitDeadlines) {
        result.status = SchedulabilityStatus::NOT_PROVEN;
        result.reason =
            "non-implicit deadlines: U <= 1 is necessary but not sufficient "
            "for EDF with this deadline model";
        return result;
    }

    result.status = SchedulabilityStatus::SCHEDULABLE;
    result.reason =
        "implicit-deadline periodic tasks: U <= 1 is necessary and "
        "sufficient for EDF on a single CPU";
    return result;
}

} // namespace ahs
