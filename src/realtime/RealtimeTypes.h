#pragma once

#include <optional>
#include <string>
#include <vector>

#include "../core/Task.h"

namespace ahs {

/*
 * Phase 7 real-time scheduling intelligence.
 *
 * This header defines the shared structured result types and small helper
 * functions used by every real-time analyzer. Analysis classes decide
 * whether a workload can be scheduled and whether deadlines are met; they
 * never make dispatch decisions and never execute anything.
 */

// ---------------------------------------------------------------------------
// Shared constants
// ---------------------------------------------------------------------------

// Floating-point tolerance used when comparing utilization values.
constexpr double kUtilizationTolerance = 1e-9;

// Utilization capacity of the single simulated CPU.
constexpr double kSingleCpuCapacity = 1.0;

// ---------------------------------------------------------------------------
// Helpers on the existing AHS-RTOS Task model
// ---------------------------------------------------------------------------

/*
 * CPU execution requirement of a task: the sum of its CPU phase durations.
 *
 * The execution engine uses the CPU phase sum as simulated work.
 * I/O phases never consume the simulated CPU and are therefore excluded.
 * This mirrors how the engine accounts cpuBusyTime.
 */
[[nodiscard]] inline long long cpuExecutionRequirement(const Task& task) {
    long long total = 0;
    for (const Phase& phase : task.getPhases()) {
        if (phase.type == PhaseType::CPU) {
            total += phase.duration;
        }
    }
    return total;
}

/*
 * I/O execution requirement of a task: the sum of its I/O phase durations.
 *
 * Symmetric to cpuExecutionRequirement. I/O phases do not consume the
 * simulated CPU; this quantity is used by workload classification to compute
 * the CPU/I/O mix of a task.
 */
[[nodiscard]] inline long long ioExecutionRequirement(const Task& task) {
    long long total = 0;
    for (const Phase& phase : task.getPhases()) {
        if (phase.type == PhaseType::IO) {
            total += phase.duration;
        }
    }
    return total;
}

/*
 * Absolute deadline of a task: release (arrival) time plus relative deadline.
 * long long arithmetic avoids integer overflow on large inputs.
 */
[[nodiscard]] inline long long absoluteDeadline(const Task& task) {
    return static_cast<long long>(task.getArrivalTime()) + task.getDeadline();
}

/*
 * Per-task utilization u_i = C_i / T_i for a periodic real-time task.
 *
 * Precondition: the task has been validated (period > 0 and a positive CPU
 * execution requirement). All analyzers validate before calling this helper,
 * so no division by zero can occur here.
 */
[[nodiscard]] inline double taskUtilization(const Task& task) {
    return static_cast<double>(cpuExecutionRequirement(task)) /
           static_cast<double>(task.getPeriod());
}

// A positive declared WCET can increase the analysis budget. A lower
// declaration cannot reduce the demand already present in the workload.
[[nodiscard]] inline long long analyticalCpuBudget(const Task& task) {
    const auto phaseDemand = cpuExecutionRequirement(task);
    return phaseDemand >= task.getWcet() ? phaseDemand : task.getWcet();
}

[[nodiscard]] inline double analyticalTaskUtilization(const Task& task) {
    return static_cast<double>(analyticalCpuBudget(task)) / task.getPeriod();
}

[[nodiscard]] inline bool exceedsIndividualDeadline(const Task& task) {
    return analyticalCpuBudget(task) + ioExecutionRequirement(task) > task.getDeadline();
}

// True when the task has an implicit deadline (deadline == period).
[[nodiscard]] inline bool hasImplicitDeadline(const Task& task) {
    return task.getDeadline() == task.getPeriod();
}

// ---------------------------------------------------------------------------
// Real-time input validation
// ---------------------------------------------------------------------------

struct RealtimeTaskCheck {
    bool valid = true;
    std::string reason;
};

/*
 * Validate a task for periodic real-time analysis:
 *  - arrival time is non-negative (also enforced by the Task constructor)
 *  - deadline is positive
 *  - period is positive
 *  - the task has a positive CPU execution requirement
 */
[[nodiscard]] inline RealtimeTaskCheck checkRealtimeTask(const Task& task) {
    if (task.getArrivalTime() < 0) {
        return {false, "arrival time must be non-negative"};
    }
    if (task.getDeadline() <= 0) {
        return {false, "deadline must be positive"};
    }
    if (task.getPeriod() <= 0) {
        return {false, "period must be positive"};
    }
    if (cpuExecutionRequirement(task) <= 0) {
        return {false, "task has no CPU execution requirement"};
    }
    return {};
}

// ---------------------------------------------------------------------------
// Result types
// ---------------------------------------------------------------------------

/*
 * Outcome of a schedulability test.
 *
 * SCHEDULABLE     - the workload is proven schedulable by the applied test.
 * NOT_PROVEN      - the applied test could not prove schedulability. This is
 *                   NOT a failure; the workload may still be schedulable.
 * NOT_SCHEDULABLE - the workload is proven not schedulable.
 * INVALID_INPUT   - the workload is not valid for analysis.
 */
enum class SchedulabilityStatus {
    SCHEDULABLE,
    NOT_PROVEN,
    NOT_SCHEDULABLE,
    INVALID_INPUT,
};

struct AnalysisResult {
    bool valid = false;
    SchedulabilityStatus status = SchedulabilityStatus::INVALID_INPUT;
    double utilization = 0.0;
    // Utilization bound applied by the test (0 when no bound is applicable).
    double bound = 0.0;
    std::string reason;

    [[nodiscard]] bool schedulable() const noexcept {
        return status == SchedulabilityStatus::SCHEDULABLE;
    }
};

// ---------------------------------------------------------------------------
// Response-time analysis result types (Phase 10)
// ---------------------------------------------------------------------------

/*
 * Per-task outcome of fixed-priority response-time analysis.
 *
 * responseTime is the worst-case response-time bound derived from the busy
 * window of the task; it is meaningful only when schedulable is true. For a
 * task proven unschedulable the bound is unbounded (infinite), so
 * responseTime is reported as 0 and the failure is described by reason.
 *
 * converged reports whether the iterative busy-window computation reached a
 * definite verdict. It is false only when the deterministic analysis guard
 * stopped the computation before establishing a verdict.
 */
struct ResponseTimeTaskResult {
    int taskId = 0;
    // CPU execution requirement of the task (sum of CPU phase durations).
    long long executionRequirement = 0;
    long long period = 0;
    long long deadline = 0;
    // Worst-case response-time bound; valid when schedulable, otherwise 0.
    long long responseTime = 0;
    bool schedulable = false;
    bool converged = true;
    std::string reason;
};

/*
 * Overall result of fixed-priority response-time analysis.
 *
 * tasks holds one entry per task in rate-monotonic priority order (highest
 * priority first), which is the order the busy-window analysis processes.
 */
struct ResponseTimeResult {
    bool valid = false;
    bool allSchedulable = false;
    std::vector<ResponseTimeTaskResult> tasks;
    // Reason for an invalid input; empty when the analysis was performed.
    std::string reason;

    [[nodiscard]] bool schedulable() const noexcept {
        return valid && allSchedulable;
    }
};

struct TaskUtilization {
    int taskId = 0;
    double utilization = 0.0;
};

struct UtilizationResult {
    bool valid = false;
    double totalUtilization = 0.0;
    double capacity = kSingleCpuCapacity;
    bool exceedsCapacity = false;
    std::size_t taskCount = 0;
    std::vector<TaskUtilization> perTask;
    std::string reason;
};

struct TaskDeadlineResult {
    int taskId = 0;
    // Actual completion time from the ExecutionResult (nullopt if never
    // completed during the simulated execution).
    std::optional<int> completionTime;
    // Absolute deadline of the task (arrival time + relative deadline).
    long long deadline = 0;
    bool completed = false;
    bool metDeadline = false;
};

struct OverallDeadlineResult {
    bool allDeadlinesMet = false;
    std::size_t missedCount = 0;
    std::vector<TaskDeadlineResult> taskResults;
};

// Real-time policies supported by the schedulability analysis layer.
enum class RealtimePolicy { RATE_MONOTONIC, EDF };

[[nodiscard]] inline std::string realtimePolicyName(RealtimePolicy policy) {
    switch (policy) {
        case RealtimePolicy::RATE_MONOTONIC:
            return "RM";
        case RealtimePolicy::EDF:
            return "EDF";
    }
    return "UNKNOWN";
}

} // namespace ahs
