#pragma once

#include "Scheduler.h"

namespace ahs {

/*
 * RMScheduler
 *
 * Rate Monotonic scheduling.
 *
 * Convention: SHORTER period = HIGHER priority.
 *
 * Among READY tasks, selects the one with the shortest (smallest)
 * period value.
 * Tie-break: lowest task ID (deterministic).
 */
class RMScheduler : public Scheduler {
public:
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] const Task* selectNextTask(
        const std::vector<const Task*>& eligibleTasks) const override;
};

} // namespace ahs
