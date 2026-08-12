#pragma once

#include "Scheduler.h"

namespace ahs {

/*
 * SJFScheduler
 *
 * Shortest Job First (non-preemptive).
 *
 * Among READY tasks, selects the one with the shortest current
 * CPU burst (remaining time in the current CPU phase).
 * Tie-break: earliest arrival time, then lowest task ID.
 */
class SJFScheduler : public Scheduler {
public:
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] const Task* selectNextTask(
        const std::vector<const Task*>& eligibleTasks) const override;
};

} // namespace ahs
