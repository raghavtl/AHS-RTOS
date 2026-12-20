#pragma once

#include "Scheduler.h"

namespace ahs {

/*
 * RMScheduler
 *
 * Rate Monotonic scheduling (fixed priorities).
 *
 * Convention: SHORTER period = HIGHER priority.
 *
 * Among READY tasks, selects the one with the shortest (smallest)
 * period value. Tasks with equal periods share the same fixed priority;
 * the deterministic tie-break follows the project convention:
 * earliest arrival, then lowest task ID.
 *
 * The priority order is therefore (period, arrival time, task ID).
 * Selection is a single O(n) scan of the eligible set with no
 * allocations and no mutation of any task.
 */
class RMScheduler : public Scheduler {
public:
    std::optional<long long> preemptionRank(const Task& task, std::size_t) const override;
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] const Task* selectNextTask(
        const std::vector<const Task*>& eligibleTasks) const override;
};

} // namespace ahs
