#include "RMAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace ahs {

double RMAnalyzer::utilizationBound(std::size_t taskCount) {
    const double n = static_cast<double>(taskCount);
    return n * (std::pow(2.0, 1.0 / n) - 1.0);
}

AnalysisResult RMAnalyzer::analyze(const Workload& workload) const {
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
    result.bound = utilizationBound(count);

    // Total utilization above capacity is a necessary-condition failure for
    // any deadline model: no single-CPU algorithm can schedule the workload.
    if (total > kSingleCpuCapacity + kUtilizationTolerance) {
        result.status = SchedulabilityStatus::NOT_SCHEDULABLE;
        result.reason =
            "total utilization exceeds single-CPU capacity; "
            "no real-time policy can schedule the workload";
        return result;
    }

    // The classical bound is only proven for implicit-deadline periodic
    // task sets. It must not be applied to any other deadline model.
    if (!implicitDeadlines) {
        result.status = SchedulabilityStatus::NOT_PROVEN;
        result.reason =
            "non-implicit deadlines: the RM utilization bound is not a "
            "sufficient test for this deadline model";
        return result;
    }

    if (total <= result.bound + kUtilizationTolerance) {
        result.status = SchedulabilityStatus::SCHEDULABLE;
        result.reason = "total utilization satisfies the RM utilization bound";
        return result;
    }

    result.status = SchedulabilityStatus::NOT_PROVEN;
    result.reason =
        "total utilization is above the RM utilization bound; "
        "the bound is sufficient but not necessary, so schedulability "
        "is not proven";
    return result;
}

std::vector<int> RMAnalyzer::rmPriorityOrdering(
    const Workload& workload) const {
    std::vector<const Task*> tasks;
    tasks.reserve(workload.taskCount());
    for (const auto& task : workload) {
        tasks.push_back(&task);
    }
    std::stable_sort(tasks.begin(), tasks.end(),
                     [](const Task* lhs, const Task* rhs) {
                         if (lhs->getPeriod() != rhs->getPeriod()) {
                             return lhs->getPeriod() < rhs->getPeriod();
                         }
                         return lhs->getId() < rhs->getId();
                     });
    std::vector<int> ids;
    ids.reserve(tasks.size());
    for (const Task* task : tasks) {
        ids.push_back(task->getId());
    }
    return ids;
}

} // namespace ahs
