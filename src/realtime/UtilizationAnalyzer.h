#pragma once

#include "../workload/Workload.h"
#include "RealtimeTypes.h"

namespace ahs {

/*
 * UtilizationAnalyzer
 *
 * Responsibility: compute CPU utilization of a workload.
 *
 * For each periodic real-time task, utilization is
 *
 *     u_i = C_i / T_i
 *
 * where C_i is the task's CPU execution requirement (sum of its CPU phase
 * durations, see cpuExecutionRequirement) and T_i is its period.
 *
 * The single-CPU capacity is 1.0 by default and is configurable. Capacity is
 * a system property, not a hard-coded scheduling threshold.
 */
class UtilizationAnalyzer {
public:
    explicit UtilizationAnalyzer(double capacity = kSingleCpuCapacity);

    [[nodiscard]] UtilizationResult analyze(const Workload& workload) const;

private:
    double capacity_;
};

} // namespace ahs
