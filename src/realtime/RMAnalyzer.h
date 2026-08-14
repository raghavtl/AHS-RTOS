#pragma once

#include <vector>

#include "../workload/Workload.h"
#include "RealtimeTypes.h"

namespace ahs {

/*
 * RMAnalyzer
 *
 * Responsibility: rate-monotonic schedulability analysis of a periodic task
 * set on a single CPU. Two complementary tests are provided:
 *
 *  - analyze(): the classical Liu & Layland utilization-bound test, a
 *    sufficient but not necessary condition for implicit-deadline
 *    (deadline == period) periodic task sets. Results are reported through
 *    SchedulabilityStatus so an inconclusive result is never mistaken for
 *    failure:
 *
 *      - total utilization above single-CPU capacity  -> NOT_SCHEDULABLE
 *      - implicit deadlines and U <= bound             -> SCHEDULABLE
 *      - implicit deadlines and U  > bound             -> NOT_PROVEN
 *      - non-implicit deadlines (bound not applicable) -> NOT_PROVEN
 *
 *  - analyzeResponseTimes(): exact fixed-priority response-time analysis for
 *    the RM priority order. It applies the standard busy-window method
 *    (Audsley/Lehoczky), which subsumes the classical iterative equation
 *
 *        R_i^(k+1) = C_i + sum_j ceil(R_i^(k) / T_j) * C_j
 *
 *    and is exact for implicit, constrained, and arbitrary deadline models.
 *    Unlike the utilization bound it is necessary and sufficient, so it can
 *    prove schedulability where analyze() returns NOT_PROVEN, and it proves
 *    unschedulability exactly where the workload is truly infeasible.
 *
 * Scope: single CPU, synchronous periodic release (critical instant at
 * t = 0), CPU execution requirement only (I/O phases are excluded, matching
 * cpuExecutionRequirement). Arrival times are not part of the periodic
 * release model, exactly as in the existing utilization-based analyzers.
 */
class RMAnalyzer {
public:
    [[nodiscard]] AnalysisResult analyze(const Workload& workload) const;

    /*
     * Task IDs ordered by rate-monotonic priority: shortest period first,
     * equal periods tie-broken by lowest task ID. This is a pure projection
     * and does not validate the workload.
     */
    [[nodiscard]] std::vector<int> rmPriorityOrdering(
        const Workload& workload) const;

    /*
     * Exact fixed-priority response-time analysis in RM priority order.
     * Every task is validated with checkRealtimeTask; an invalid task makes
     * the whole analysis invalid (INVALID_INPUT semantics through valid).
     * An empty workload is trivially schedulable. The result is independent
     * of task insertion order and of the simulation.
     */
    [[nodiscard]] ResponseTimeResult analyzeResponseTimes(
        const Workload& workload) const;

private:
    static double utilizationBound(std::size_t taskCount);

    // Tasks ordered by RM priority, highest priority first. Pure projection.
    static std::vector<const Task*> orderedByRmPriority(
        const Workload& workload);

    /*
     * Interference from strictly higher-priority tasks on a busy-window
     * value w: sum_j ceil(w / T_j) * C_j. The result is saturated at
     * abortBound + 1 when any term would push the sum past abortBound, which
     * callers interpret as a proven deadline miss.
     */
    static long long hpInterference(
        const std::vector<const Task*>& higherPriority,
        long long busyWindow,
        long long abortBound);

    /*
     * Worst-case response time of one task given its strictly higher-priority
     * tasks. The busy window is iterated for jobs q = 0, 1, 2, ... until the
     * window drains (W_i(q) <= (q + 1) * T_i) or a job's response time is
     * proven to exceed the deadline. Preconditions: the task is validated
     * (period > 0, deadline > 0, CPU requirement > 0) and the tasks in
     * higherPriority are validated.
     */
    static ResponseTimeTaskResult analyzeSingleTask(
        const Task& task,
        const std::vector<const Task*>& higherPriority);
};

} // namespace ahs
