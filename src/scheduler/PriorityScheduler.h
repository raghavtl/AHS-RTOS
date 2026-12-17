#pragma once

#include "Scheduler.h"

namespace ahs {

/*
 * PriorityScheduler
 *
 * Priority scheduling.
 *
 * Convention: HIGHER numeric priority value = HIGHER priority.
 *
 * Among READY tasks, selects the one with the highest numeric
 * priority value.
 * Tie-break: earliest arrival time, then lowest task ID.
 */
class PriorityScheduler : public Scheduler {
public:
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] const Task* selectNextTask(
        const std::vector<const Task*>& eligibleTasks) const override;
};

} // namespace ahs
