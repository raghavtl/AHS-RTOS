#pragma once

#include "Scheduler.h"

namespace ahs {

/*
 * EDFScheduler
 *
 * Earliest Deadline First scheduling (dynamic priorities).
 *
 * Among READY tasks, selects the one with the earliest ABSOLUTE deadline,
 * where the absolute deadline of a task is its arrival/release time plus
 * its relative deadline:
 *
 *     absolute deadline = arrival time + relative deadline
 *
 * The absolute deadline is recomputed on every dispatch, so newly
 * available tasks are always considered with their correct deadline.
 * The task model represents one job per task, so each task's absolute
 * deadline is fixed for the lifetime of that job.
 *
 * Tie-break (project convention): earliest arrival, then lowest task ID.
 *
 * Selection is a single O(n) scan of the eligible set with no
 * allocations and no mutation of any task.
 */
class EDFScheduler : public Scheduler {
public:
    std::optional<long long> preemptionRank(const Task& task, std::size_t) const override;
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] const Task* selectNextTask(
        const std::vector<const Task*>& eligibleTasks) const override;
};

} // namespace ahs
