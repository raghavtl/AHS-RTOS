#pragma once

#include "../core/Task.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace ahs {

/*
 * Phase 8 workload classification types.
 *
 * The classifier inspects the ACTUAL AHS-RTOS Task model (phases, deadline,
 * period, priority) and describes workload characteristics. It never makes
 * scheduling decisions and never executes anything; it only describes what
 * the workload looks like.
 */

// ---------------------------------------------------------------------------
// Centralized, named, documented classification thresholds
// ---------------------------------------------------------------------------

// A task/workload is CPU-bound when its CPU execution is at least this
// multiple of its I/O execution (ratio >= kCpuBoundRatio). Inclusive.
inline constexpr double kCpuBoundRatio = 2.0;

// A task/workload is I/O-bound when its CPU execution is at most this
// fraction of its I/O execution (ratio <= kIoBoundRatio). Inclusive.
inline constexpr double kIoBoundRatio = 0.5;

// Ratios strictly between the two thresholds are MIXED. The bounds are
// symmetric reciprocals (2.0 and 0.5), so an equal CPU/I/O split (ratio 1.0)
// falls exactly in the middle of the MIXED band.
//
// These thresholds are a documented heuristic for this simulation; they are
// not derived from a formal workload model. They are configurable per
// WorkloadClassifier instance for experiments.

// ---------------------------------------------------------------------------
// Classification enums
// ---------------------------------------------------------------------------

// How a task or the whole workload mixes CPU and I/O work.
enum class ComputeMix {
    NONE,       // no CPU or I/O work at all
    CPU_BOUND,
    IO_BOUND,
    MIXED,
};

[[nodiscard]] constexpr const char* selectionObjectiveName(ComputeMix mix) {
    return mix == ComputeMix::IO_BOUND ? "RESPONSE_FIRST" : "TURNAROUND_FIRST";
}

// Real-time nature of a single task.
enum class TaskNature {
    GENERAL,            // no deadline
    REAL_TIME,          // deadline > 0
    PERIODIC_REAL_TIME, // deadline > 0 and period > 0
};

// Criticality is declared separately from the timing model.
enum class DeadlineClass { NONE, UNSPECIFIED, SOFT_REAL_TIME, HARD_REAL_TIME };

[[nodiscard]] inline DeadlineClass deadlineClassFor(const Task& task) {
    if (task.getDeadline() <= 0) return DeadlineClass::NONE;
    if (task.getCriticality() == TaskCriticality::HARD) return DeadlineClass::HARD_REAL_TIME;
    if (task.getCriticality() == TaskCriticality::SOFT) return DeadlineClass::SOFT_REAL_TIME;
    return DeadlineClass::UNSPECIFIED;
}

[[nodiscard]] inline const char* deadlineClassName(DeadlineClass type) {
    switch (type) {
        case DeadlineClass::NONE: return "NONE";
        case DeadlineClass::UNSPECIFIED: return "UNSPECIFIED";
        case DeadlineClass::SOFT_REAL_TIME: return "SOFT_REAL_TIME";
        case DeadlineClass::HARD_REAL_TIME: return "HARD_REAL_TIME";
    }
    return "UNKNOWN";
}

// Primary label for the whole workload. For real-time workloads the label
// describes the real-time structure; the separate computeMix field always
// holds the aggregate CPU/I/O mix, so neither dimension is lost.
enum class WorkloadType {
    GENERAL,
    CPU_BOUND,
    IO_BOUND,
    MIXED,
    REAL_TIME,
    PERIODIC_REAL_TIME,
};

[[nodiscard]] inline const char* computeMixName(ComputeMix mix) {
    switch (mix) {
        case ComputeMix::NONE: return "NONE";
        case ComputeMix::CPU_BOUND: return "CPU_BOUND";
        case ComputeMix::IO_BOUND: return "IO_BOUND";
        case ComputeMix::MIXED: return "MIXED";
    }
    return "UNKNOWN";
}

[[nodiscard]] inline const char* taskNatureName(TaskNature nature) {
    switch (nature) {
        case TaskNature::GENERAL: return "GENERAL";
        case TaskNature::REAL_TIME: return "REAL_TIME";
        case TaskNature::PERIODIC_REAL_TIME: return "PERIODIC_REAL_TIME";
    }
    return "UNKNOWN";
}

[[nodiscard]] inline const char* workloadTypeName(WorkloadType type) {
    switch (type) {
        case WorkloadType::GENERAL: return "GENERAL";
        case WorkloadType::CPU_BOUND: return "CPU_BOUND";
        case WorkloadType::IO_BOUND: return "IO_BOUND";
        case WorkloadType::MIXED: return "MIXED";
        case WorkloadType::REAL_TIME: return "REAL_TIME";
        case WorkloadType::PERIODIC_REAL_TIME: return "PERIODIC_REAL_TIME";
    }
    return "UNKNOWN";
}

// ---------------------------------------------------------------------------
// Per-task classification result
// ---------------------------------------------------------------------------

struct TaskClassification {
    int taskId = 0;
    int arrival = 0;
    int priority = 0;
    int period = 0;
    int deadline = 0;

    long long cpuExecution = 0;
    long long ioExecution = 0;
    std::size_t cpuPhaseCount = 0;
    std::size_t ioPhaseCount = 0;

    bool hasDeadline = false;
    bool hasPeriod = false;
    bool periodicRealTime = false;

    // CPU/I/O ratio (cpu / io). nullopt when the task has no I/O work.
    std::optional<double> cpuIoRatio;

    // Per-task utilization (C/T) when the task has a positive period.
    std::optional<double> utilization;

    ComputeMix computeMix = ComputeMix::NONE;
    TaskNature nature = TaskNature::GENERAL;
    DeadlineClass deadlineClass = DeadlineClass::NONE;

    [[nodiscard]] bool operator==(const TaskClassification&) const = default;
};

// ---------------------------------------------------------------------------
// Workload-level classification result
// ---------------------------------------------------------------------------

struct WorkloadClassification {
    // false when any task failed validation; reason then describes the error.
    bool valid = false;
    std::string reason;

    std::size_t taskCount = 0;
    std::size_t coreCount = 1;
    std::size_t releaseTimes = 0;
    int firstArrival = 0;
    int lastArrival = 0;
    std::size_t deadlineCount = 0;
    std::size_t periodicCount = 0;
    std::size_t periodicDeadlineCount = 0;
    std::size_t softRealTimeCount = 0;
    std::size_t hardRealTimeCount = 0;

    long long totalCpuExecution = 0;
    long long totalIoExecution = 0;
    std::size_t totalCpuPhaseCount = 0;
    std::size_t totalIoPhaseCount = 0;

    // Aggregate CPU/I/O ratio. nullopt when the workload has no I/O work.
    std::optional<double> cpuIoRatio;

    // Real-time / periodic presence flags (order-independent aggregates).
    bool realTimePresent = false;     // any task with deadline > 0
    bool periodicPresent = false;     // any task with period > 0
    bool allRealTime = false;         // every task has deadline > 0
    bool allPeriodicRealTime = false; // every task has deadline > 0 and period > 0

    // Priority semantics.
    bool hasExplicitPriorities = false; // any task priority > 0
    bool prioritiesDistinct = false;    // >= 2 tasks with differing priorities

    // Utilization: sum of per-task C/T over tasks with a period. Only
    // meaningful when hasUtilization is true (non-empty and every task has a
    // positive period); otherwise totalUtilization is zero.
    double totalUtilization = 0.0;
    bool hasUtilization = false;

    // Primary label and aggregate compute mix. For real-time workloads the
    // primary label reflects the real-time structure and computeMix still
    // carries the CPU/I/O mix, so neither dimension is lost.
    WorkloadType type = WorkloadType::GENERAL;
    ComputeMix computeMix = ComputeMix::NONE;

    // Per-task classifications, canonical (sorted ascending by task ID) so
    // identical task sets always yield identical results regardless of the
    // order in which the tasks were added to the Workload.
    std::vector<TaskClassification> tasks;

    [[nodiscard]] bool operator==(const WorkloadClassification&) const = default;
};

} // namespace ahs
