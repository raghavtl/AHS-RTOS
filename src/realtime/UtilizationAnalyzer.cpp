#include "UtilizationAnalyzer.h"

#include <string>

namespace ahs {

UtilizationAnalyzer::UtilizationAnalyzer(double capacity)
    : capacity_(capacity) {}

UtilizationResult UtilizationAnalyzer::analyze(const Workload& workload) const {
    UtilizationResult result;
    result.capacity = capacity_;
    result.taskCount = workload.taskCount();

    // Capacity must be a positive system property. `!(capacity_ > 0.0)` also
    // rejects NaN, which never compares greater than zero.
    if (!(capacity_ > 0.0)) {
        result.reason = "capacity must be positive";
        return result;
    }

    // Validate every task before computing any utilization value.
    for (const auto& task : workload) {
        const auto check = checkRealtimeTask(task);
        if (!check.valid) {
            result.reason = "task " + std::to_string(task.getId()) +
                            " is invalid: " + check.reason;
            return result;
        }
    }

    result.valid = true;

    for (const auto& task : workload) {
        const double u = taskUtilization(task);
        result.perTask.push_back(TaskUtilization{task.getId(), u});
        result.totalUtilization += u;
    }

    result.exceedsCapacity =
        result.totalUtilization > capacity_ + kUtilizationTolerance;

    return result;
}

} // namespace ahs
