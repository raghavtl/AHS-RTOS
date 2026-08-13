#pragma once

#include <memory>
#include <string>

#include "../classification/WorkloadClassification.h"
#include "../realtime/RealtimeTypes.h"
#include "../scheduler/Scheduler.h"
#include "SchedulingRecommendation.h"

namespace ahs {

/*
 * AdaptiveScheduler
 *
 * Responsibility: recommend an existing scheduler policy for a workload.
 *
 * Inputs:
 *   - a WorkloadClassification (actual task/workload characteristics)
 *   - the EDF and RM AnalysisResults from the Phase-7 schedulability layer
 *
 * Output: a deterministic SchedulingRecommendation.
 *
 * The adaptive layer NEVER executes tasks and never dispatches; execution is
 * the ExecutionEngine's job and the actual policy is always one of the
 * existing Scheduler implementations. makeScheduler() maps a recommendation
 * to the matching existing implementation.
 *
 * The decision policy is a documented heuristic SELECTION policy, not a proof
 * of optimality. No claim of optimality or guaranteed deadline safety is made
 * unless the referenced schedulability analysis actually proves the workload
 * schedulable (see SchedulingRecommendation::realTimeSafe).
 *
 * Decision policy (deterministic; the first matching rule wins):
 *
 *  1. Empty or invalid workload                     -> NONE
 *  2. Deadline-sensitive workload (realTimePresent):
 *       a. RM analysis SCHEDULABLE                  -> RATE_MONOTONIC
 *       b. EDF analysis SCHEDULABLE                 -> EDF
 *       c. either analysis NOT_SCHEDULABLE          -> EDF (reports not schedulable)
 *       d. otherwise (NOT_PROVEN)                   -> EDF (reports inconclusive)
 *  3. Non-real-time workload:
 *       a. explicit, distinct priorities            -> PRIORITY
 *       b. CPU_BOUND compute mix                    -> FCFS
 *       c. IO_BOUND compute mix                     -> SJF
 *       d. MIXED compute mix                        -> ROUND_ROBIN
 *       e. NONE/GENERAL                             -> FCFS
 */
class AdaptiveScheduler {
public:
    [[nodiscard]] SchedulingRecommendation recommend(
        const WorkloadClassification& classification,
        const AnalysisResult& edfAnalysis,
        const AnalysisResult& rmAnalysis) const;
};

// Maps a recommendation to the matching existing scheduler implementation.
// Returns nullptr only for RecommendedScheduler::NONE.
[[nodiscard]] std::unique_ptr<Scheduler> makeScheduler(
    RecommendedScheduler scheduler);

} // namespace ahs
