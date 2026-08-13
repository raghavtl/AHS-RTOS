#pragma once

#include <vector>

#include "../workload/Workload.h"
#include "RealtimeTypes.h"

namespace ahs {

/*
 * RMAnalyzer
 *
 * Responsibility: rate-monotonic schedulability analysis of a periodic task
 * set using the classical Liu & Layland utilization bound:
 *
 *     U <= n * (2^(1/n) - 1)
 *
 * The bound is a sufficient but not necessary condition for implicit-deadline
 * (deadline == period) periodic task sets. Results are therefore reported
 * through SchedulabilityStatus so an inconclusive result is never mistaken
 * for failure:
 *
 *   - total utilization above single-CPU capacity  -> NOT_SCHEDULABLE
 *   - implicit deadlines and U <= bound             -> SCHEDULABLE
 *   - implicit deadlines and U  > bound             -> NOT_PROVEN
 *   - non-implicit deadlines (bound not applicable) -> NOT_PROVEN
 *
 * The interface is designed so a future response-time analysis can be added
 * as an additional test without changing the public API.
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

private:
    static double utilizationBound(std::size_t taskCount);
};

} // namespace ahs
