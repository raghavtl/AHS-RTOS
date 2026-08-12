#pragma once

#include "Scheduler.h"

namespace ahs {

/*
 * EDFScheduler
 *
 * Earliest Deadline First scheduling.
 *
 * Among READY tasks, selects the one with the earliest (smallest)
 * deadline value.
 * Tie-break: lowest task ID (deterministic).
 */
class EDFScheduler : public Scheduler {
public:
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] const Task* selectNextTask(
        const std::vector<const Task*>& eligibleTasks) const override;
};

} // namespace ahs
