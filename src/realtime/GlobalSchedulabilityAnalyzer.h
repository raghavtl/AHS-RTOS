#ifndef AHS_RTOS_REALTIME_GLOBAL_SCHEDULABILITY_ANALYZER_H
#define AHS_RTOS_REALTIME_GLOBAL_SCHEDULABILITY_ANALYZER_H

#include "RealtimeTypes.h"

#include "../workload/Workload.h"

#include <cstddef>

namespace ahs {

/*
 * Multiprocessor schedulability analysis for global EDF (G-EDF), the
 * scheduling model of Phase 16, on a system of `m` identical processors
 * (Phase 17).
 *
 * The analyzer applies two classical tests:
 *
 *  1. Necessary condition: U <= m, where U is the total task utilization.
 *     Total work at rate U cannot be completed on m processors, so any
 *     workload with U > m is proven NOT_SCHEDULABLE under any deadline
 *     model.
 *
 *  2. Sufficient condition (capacity bound): for periodic tasks with
 *     implicit deadlines (D = T) and utilization u_max = max_i u_i,
 *     G-EDF is schedulable whenever
 *
 *         U <= m - (m - 1) * u_max.
 *
 *     This is the classical capacity bound for G-EDF; the test is
 *     sufficient but NOT necessary, so a workload satisfying U <= m while
 *     exceeding the bound is reported as NOT_PROVEN rather than
 *     NOT_SCHEDULABLE.
 *
 * On a single processor (m = 1) the capacity bound degenerates to the
 * classical EDF utilization test U <= 1, which matches the repository's
 * single-CPU EDF analyzer.
 */
class GlobalSchedulabilityAnalyzer {
public:
    // Analyzes `workload` on `coreCount` identical processors.
    [[nodiscard]] AnalysisResult analyze(const Workload& workload,
                                         std::size_t coreCount) const;
};

} // namespace ahs

#endif // AHS_RTOS_REALTIME_GLOBAL_SCHEDULABILITY_ANALYZER_H