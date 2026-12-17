#include "WorkloadClassifier.h"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>

#include "../realtime/RealtimeTypes.h"

namespace ahs {

namespace {

// Reason a task is invalid for classification, or empty when valid.
// Phase durations are guaranteed positive by Task::addPhase, so only the
// scalar fields need validation here.
std::string validationError(const Task& task) {
    if (task.getId() < 0) {
        return "id must be non-negative";
    }
    if (task.getArrivalTime() < 0) {
        return "arrival time must be non-negative";
    }
    if (task.getDeadline() < 0) {
        return "deadline must be non-negative";
    }
    if (task.getPeriod() < 0) {
        return "period must be non-negative";
    }
    if (task.getWcet() < 0) {
        return "wcet must be non-negative";
    }
    if (task.getCriticality() != TaskCriticality::UNSPECIFIED && task.getDeadline() == 0) {
        return "declared criticality requires a positive deadline";
    }
    if (task.getPriority() < 0) {
        return "priority must be non-negative";
    }
    return {};
}

} // namespace

WorkloadClassifier::WorkloadClassifier(double cpuBoundRatio, double ioBoundRatio)
    : cpuBoundRatio_(cpuBoundRatio), ioBoundRatio_(ioBoundRatio) {
    if (!(cpuBoundRatio_ > 1.0)) {
        throw std::invalid_argument("cpuBoundRatio must be > 1.0");
    }
    if (!(ioBoundRatio_ < 1.0)) {
        throw std::invalid_argument("ioBoundRatio must be < 1.0");
    }
    if (!(ioBoundRatio_ < cpuBoundRatio_)) {
        throw std::invalid_argument(
            "ioBoundRatio must be less than cpuBoundRatio");
    }
}

ComputeMix WorkloadClassifier::computeMixFor(
    long long cpu,
    long long io,
    std::optional<double>& ratioOut) const {
    if (cpu <= 0 && io <= 0) {
        ratioOut.reset();
        return ComputeMix::NONE;
    }
    if (io <= 0) {
        // Pure CPU: the ratio is undefined (infinite); avoid division by zero.
        ratioOut.reset();
        return ComputeMix::CPU_BOUND;
    }
    const double ratio = static_cast<double>(cpu) / static_cast<double>(io);
    ratioOut = ratio;
    if (ratio >= cpuBoundRatio_) {
        return ComputeMix::CPU_BOUND;
    }
    if (ratio <= ioBoundRatio_) {
        return ComputeMix::IO_BOUND;
    }
    return ComputeMix::MIXED;
}

WorkloadClassification WorkloadClassifier::classify(
    const Workload& workload, std::size_t cores) const {
    WorkloadClassification result;
    result.taskCount = workload.taskCount();
    result.coreCount = cores;

    if (workload.empty()) {
        result.valid = true;
        result.type = WorkloadType::GENERAL;
        result.computeMix = ComputeMix::NONE;
        result.reason = "empty workload";
        return result;
    }

    // Validation pass precedes any computation (deterministic, no partial work
    // is exposed when a task is invalid).
    for (const auto& task : workload) {
        const std::string error = validationError(task);
        if (!error.empty()) {
            result.reason =
                "task " + std::to_string(task.getId()) + " is invalid: " + error;
            return result;
        }
    }

    result.valid = true;

    // Per-task classification pass.
    result.tasks.reserve(workload.taskCount());
    for (const auto& task : workload) {
        TaskClassification tc;
        tc.taskId = task.getId();
        tc.arrival = task.getArrivalTime();
        tc.priority = task.getPriority();
        tc.period = task.getPeriod();
        tc.deadline = task.getDeadline();
        tc.cpuExecution = cpuExecutionRequirement(task);
        tc.ioExecution = ioExecutionRequirement(task);
        for (const Phase& phase : task.getPhases()) {
            if (phase.type == PhaseType::CPU) {
                ++tc.cpuPhaseCount;
            } else {
                ++tc.ioPhaseCount;
            }
        }
        tc.hasDeadline = task.getDeadline() > 0;
        tc.hasPeriod = task.getPeriod() > 0;
        tc.periodicRealTime = tc.hasDeadline && tc.hasPeriod;
        tc.deadlineClass = deadlineClassFor(task);
        tc.nature = tc.periodicRealTime ? TaskNature::PERIODIC_REAL_TIME
                    : tc.hasDeadline ? TaskNature::REAL_TIME
                                     : TaskNature::GENERAL;
        tc.computeMix =
            computeMixFor(tc.cpuExecution, tc.ioExecution, tc.cpuIoRatio);
        if (task.getPeriod() > 0) {
            tc.utilization = taskUtilization(task);
        }
        result.tasks.push_back(std::move(tc));
    }

    // Canonical order (ascending task ID) so identical task sets classify
    // identically regardless of insertion order and the aggregate sums below
    // are computed in a deterministic order.
    std::sort(result.tasks.begin(), result.tasks.end(),
              [](const TaskClassification& lhs, const TaskClassification& rhs) {
                  return lhs.taskId < rhs.taskId;
              });

    // Aggregation over the canonical order.
    bool allPeriodic = true;
    bool allRealTime = true;
    bool allPeriodicRealTime = true;
    bool allPrioritiesEqual = true;
    bool seenFirstTask = false;
    int firstPriority = 0;
    std::set<int> releases;

    for (const TaskClassification& tc : result.tasks) {
        releases.insert(tc.arrival);
        result.deadlineCount += tc.hasDeadline;
        result.periodicCount += tc.hasPeriod;
        result.periodicDeadlineCount += tc.periodicRealTime;
        result.softRealTimeCount += tc.deadlineClass == DeadlineClass::SOFT_REAL_TIME;
        result.hardRealTimeCount += tc.deadlineClass == DeadlineClass::HARD_REAL_TIME;
        result.totalCpuExecution += tc.cpuExecution;
        result.totalIoExecution += tc.ioExecution;
        result.totalCpuPhaseCount += tc.cpuPhaseCount;
        result.totalIoPhaseCount += tc.ioPhaseCount;

        if (tc.hasDeadline) {
            result.realTimePresent = true;
        } else {
            allRealTime = false;
        }
        if (tc.hasPeriod) {
            result.periodicPresent = true;
        }
        if (!tc.periodicRealTime) {
            allPeriodicRealTime = false;
        }

        if (tc.utilization.has_value()) {
            result.totalUtilization += *tc.utilization;
        } else {
            allPeriodic = false;
        }

        if (tc.priority > 0) {
            result.hasExplicitPriorities = true;
        }
        if (!seenFirstTask) {
            firstPriority = tc.priority;
            seenFirstTask = true;
        } else if (tc.priority != firstPriority) {
            allPrioritiesEqual = false;
        }
    }

    result.releaseTimes = releases.size();
    result.firstArrival = *releases.begin();
    result.lastArrival = *releases.rbegin();
    result.allRealTime = allRealTime;
    result.allPeriodicRealTime = allPeriodicRealTime;
    result.prioritiesDistinct = result.taskCount >= 2 && !allPrioritiesEqual;
    result.hasUtilization = allPeriodic && result.taskCount > 0;
    if (!result.hasUtilization) {
        result.totalUtilization = 0.0;
    }

    result.computeMix = computeMixFor(
        result.totalCpuExecution, result.totalIoExecution, result.cpuIoRatio);

    // Primary workload label. For real-time workloads the label describes the
    // real-time structure; the compute mix stays available in computeMix.
    if (result.allPeriodicRealTime) {
        result.type = WorkloadType::PERIODIC_REAL_TIME;
    } else if (result.allRealTime) {
        result.type = WorkloadType::REAL_TIME;
    } else if (result.realTimePresent) {
        // A mixture of real-time and general tasks.
        result.type = WorkloadType::MIXED;
    } else {
        switch (result.computeMix) {
            case ComputeMix::CPU_BOUND:
                result.type = WorkloadType::CPU_BOUND;
                break;
            case ComputeMix::IO_BOUND:
                result.type = WorkloadType::IO_BOUND;
                break;
            case ComputeMix::MIXED:
                result.type = WorkloadType::MIXED;
                break;
            case ComputeMix::NONE:
                result.type = WorkloadType::GENERAL;
                break;
        }
    }

    return result;
}

} // namespace ahs
