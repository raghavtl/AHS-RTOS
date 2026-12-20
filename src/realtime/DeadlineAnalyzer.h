#pragma once

#include "../execution/ExecutionResult.h"
#include "../workload/Workload.h"
#include "RealtimeTypes.h"

namespace ahs {

/*
 * DeadlineAnalyzer
 *
 * Responsibility: deterministic deadline feasibility reporting over actual
 * execution results.
 *
 * For every task that declares a positive relative deadline, the analyzer compares the completion time
 * reported by the ExecutionResult against the task's absolute deadline
 * (arrival time + relative deadline):
 *
 *   met  <=>  completed  AND  completionTime <= absoluteDeadline
 *
 * A task that never completed during the simulated execution is reported as
 * a missed deadline. The analyzer performs no simulation and no scheduling;
 * it only reports what actually happened.
 */
class DeadlineAnalyzer {
public:
    [[nodiscard]] OverallDeadlineResult analyze(
        const Workload& workload,
        const ExecutionResult& result) const;
};

} // namespace ahs
