#include "RMAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace ahs {

namespace {

/*
 * Deterministic guard for the outer busy-window loop (job index q).
 *
 * For any workload with a feasible single-CPU fixed-priority schedule the
 * busy window of a task drains after finitely many jobs; in practice this
 * happens within a handful of jobs. The guard is a pure safety net that
 * ends an inconclusive analysis instead of running indefinitely.
 */
constexpr long long kMaxBusyWindowJobs = 10'000LL;

} // namespace

double RMAnalyzer::utilizationBound(std::size_t taskCount) {
    if (taskCount == 0) {
        return 0.0;
    }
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
    bool hasIoSuspensions = false;
    const Task* infeasible = nullptr;

    for (const auto& task : workload) {
        const auto check = checkRealtimeTask(task);
        if (!check.valid) {
            result.reason = "task " + std::to_string(task.getId()) +
                            " is invalid: " + check.reason;
            return result;
        }
        total += analyticalTaskUtilization(task);
        if (!infeasible && exceedsIndividualDeadline(task)) infeasible = &task;
        if (!hasImplicitDeadline(task)) {
            implicitDeadlines = false;
        }
        hasIoSuspensions = hasIoSuspensions || ioExecutionRequirement(task) > 0;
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
    if (infeasible) {
        result.status = SchedulabilityStatus::NOT_SCHEDULABLE;
        result.reason = "task " + std::to_string(infeasible->getId()) +
            " has a CPU budget plus I/O demand above its relative deadline";
        return result;
    }
    if (hasIoSuspensions) {
        result.status = SchedulabilityStatus::NOT_PROVEN;
        result.reason = "CPU-only schedulability bounds do not cover I/O suspensions";
        return result;
    }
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
    const auto ordered = orderedByRmPriority(workload);
    std::vector<int> ids;
    ids.reserve(ordered.size());
    for (const Task* task : ordered) {
        ids.push_back(task->getId());
    }
    return ids;
}

std::vector<const Task*> RMAnalyzer::orderedByRmPriority(
    const Workload& workload) {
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
    return tasks;
}

ResponseTimeResult RMAnalyzer::analyzeResponseTimes(
    const Workload& workload) const {
    ResponseTimeResult result;

    for (const auto& task : workload) {
        const auto check = checkRealtimeTask(task);
        if (!check.valid) {
            result.reason = "task " + std::to_string(task.getId()) +
                            " is invalid: " + check.reason;
            return result;
        }
        if (ioExecutionRequirement(task) > 0) {
            result.reason = "CPU-only response-time analysis does not cover I/O suspensions";
            return result;
        }
    }

    result.valid = true;
    result.allSchedulable = true;

    // Process tasks in RM priority order so that every task's strictly
    // higher-priority set is already known; the result mirrors this order.
    const auto ordered = orderedByRmPriority(workload);
    std::vector<const Task*> higherPriority;
    higherPriority.reserve(ordered.size());

    for (const Task* task : ordered) {
        const auto taskResult = analyzeSingleTask(*task, higherPriority);
        result.allSchedulable = result.allSchedulable && taskResult.schedulable;
        result.tasks.push_back(taskResult);
        higherPriority.push_back(task);
    }

    return result;
}

long long RMAnalyzer::hpInterference(
    const std::vector<const Task*>& higherPriority,
    long long busyWindow,
    long long abortBound) {
    long long total = 0;
    for (const Task* task : higherPriority) {
        const long long period = task->getPeriod();
        const long long requirement = analyticalCpuBudget(*task);
        // ceil(busyWindow / period), avoiding overflow on the + period - 1
        // form; both operands are positive.
        const long long jobs =
            busyWindow / period + (busyWindow % period != 0 ? 1 : 0);
        // jobs * requirement must not overflow and must stay below the abort
        // bound; once the running total reaches abortBound any further
        // contribution proves the deadline miss, so saturation is exact.
        if (total >= abortBound || jobs > (abortBound - total) / requirement) {
            return abortBound + 1;
        }
        total += jobs * requirement;
    }
    return total;
}

ResponseTimeTaskResult RMAnalyzer::analyzeSingleTask(
    const Task& task,
    const std::vector<const Task*>& higherPriority) {
    ResponseTimeTaskResult result;
    result.taskId = task.getId();

    const long long requirement = analyticalCpuBudget(task);
    const long long period = task.getPeriod();
    const long long deadline = task.getDeadline();
    result.executionRequirement = requirement;
    result.period = period;
    result.deadline = deadline;

    // Even with zero interference the execution alone violates the deadline.
    if (requirement > deadline) {
        result.reason = "execution requirement exceeds the deadline";
        return result;
    }

    // Acceleration: if the utilization of the task together with all
    // higher-priority tasks exceeds the single-CPU capacity, no feasible
    // schedule exists, so the task is unschedulable by necessity. The
    // tolerance prevents a boundary misclassification; the exact busy-window
    // arithmetic below remains the decision authority near U == 1.
    double combinedUtilization = static_cast<double>(requirement) /
                                 static_cast<double>(period);
    for (const Task* hp : higherPriority) {
        combinedUtilization += static_cast<double>(
                                   analyticalCpuBudget(*hp)) /
                               static_cast<double>(hp->getPeriod());
    }
    if (combinedUtilization > kSingleCpuCapacity + kUtilizationTolerance) {
        result.reason =
            "combined utilization of the task and its higher-priority tasks "
            "exceeds single-CPU capacity; no feasible schedule exists";
        return result;
    }

    // Busy-window analysis for the jobs q = 0, 1, 2, ... of the task
    // (Lehoczky 1990, Audsley 1993):
    //   W_i(q) = (q + 1) * C_i + sum_{j in hp} ceil(W_i(q) / T_j) * C_j
    //   R_i(q) = W_i(q) - q * T_i
    // The window drains when W_i(q) <= (q + 1) * T_i; the task is schedulable
    // iff every job that completes inside the window meets its deadline.
    long long worstResponse = requirement;
    for (long long q = 0; q <= kMaxBusyWindowJobs; ++q) {
        // Once W exceeds q * T_i + D_i, job q provably misses its deadline;
        // every quantity is therefore bounded by this abort bound.
        const long long abortBound = q * period + deadline;

        // The window would start beyond the abort bound: proven miss.
        if (requirement > abortBound / (q + 1)) {
            result.reason =
                "response time of job " + std::to_string(q) +
                " exceeds the deadline";
            return result;
        }

        // Fixed-point iteration, monotone from (q + 1) * C_i upward; each
        // step grows by at least one unit until convergence or a proven miss,
        // so the loop terminates deterministically.
        long long busyWindow = (q + 1) * requirement;
        constexpr long long kMaxFixedPointIter = 10'000LL;
        bool converged = false;
        for (long long iter = 0; iter < kMaxFixedPointIter; ++iter) {
            const long long next = (q + 1) * requirement +
                                   hpInterference(higherPriority, busyWindow,
                                                  abortBound);
            if (next > abortBound) {
                result.reason =
                    "response time of job " + std::to_string(q) +
                    " exceeds the deadline";
                return result;
            }
            if (next == busyWindow) {
                converged = true;
                break;
            }
            busyWindow = next;
        }
        if (!converged) {
            result.converged = false;
            result.reason =
                "fixed-point iteration guard reached before a schedulability verdict";
            return result;
        }

        const long long response = busyWindow - q * period;
        worstResponse = std::max(worstResponse, response);

        if (busyWindow <= (q + 1) * period) {
            result.responseTime = worstResponse;
            result.schedulable = true;
            result.reason = "worst-case response time within the deadline";
            return result;
        }
    }

    result.converged = false;
    result.reason =
        "busy-window job guard reached before a schedulability verdict";
    return result;
}

} // namespace ahs
