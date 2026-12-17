#pragma once

#include "../workload/Workload.h"
#include "RealtimeTypes.h"

namespace ahs {

/*
 * EDFAnalyzer
 *
 * Responsibility: earliest-deadline-first schedulability analysis.
 *
 * For periodic tasks with implicit deadlines (deadline == period) on a
 * single CPU, EDF is optimal and the workload is schedulable if and only if
 *
 *     U <= 1
 *
 * This exact test is applied only when every task has an implicit deadline.
 * For constrained or arbitrary deadline models, U <= 1 is necessary but not
 * sufficient; in that case the analyzer returns NOT_PROVEN rather than
 * claiming schedulability. U > 1 is always NOT_SCHEDULABLE.
 */
class EDFAnalyzer {
public:
    [[nodiscard]] AnalysisResult analyze(const Workload& workload) const;
};

} // namespace ahs
