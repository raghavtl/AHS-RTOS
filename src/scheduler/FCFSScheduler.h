#pragma once

#include "Scheduler.h"

namespace ahs {

/*
 * FCFSScheduler
 *
 * First-Come, First-Served scheduling.
 *
 * Among READY tasks, selects the one that entered the CPU-ready queue earliest.
 * Tie-break: lowest task ID (deterministic).
 */
class FCFSScheduler : public Scheduler {
public:
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] const Task* selectNextTask(
        const std::vector<const Task*>& eligibleTasks) const override;
};

} // namespace ahs
