#pragma once

#include <algorithm>
#include <deque>
#include "Scheduler.h"

namespace ahs {

/*
 * RoundRobinScheduler
 *
 * Round-Robin scheduling with a configurable time quantum.
 *
 * Maintains a FIFO queue of READY tasks.  When the CPU is free,
 * dispatches the task at the front of the queue.  When a task is
 * preempted (quantum expires), it is moved to the back of the queue.
 *
 * New tasks and tasks returning from I/O are added to the back
 * of the queue in arrival-time order (then lowest-ID tie-breaker).
 */
class RoundRobinScheduler : public Scheduler {
public:
    explicit RoundRobinScheduler(int quantum = 2, bool dynamicQuantum = false);

    [[nodiscard]] std::string name() const override;
    [[nodiscard]] int getQuantum() const override;
    [[nodiscard]] int dispatchQuantum(
        std::size_t core, const std::vector<const Task*>& eligibleTasks) const override;
    [[nodiscard]] const Task* selectNextTask(
        const std::vector<const Task*>& eligibleTasks) const override;
    void onTaskReady(const Task* task) const override;
    void onTaskPreempted(const Task* task) const override;
    void reset() const override { queue_.clear(); }

private:
    int quantum_;
    bool dynamicQuantum_;
    mutable std::deque<const Task*> queue_;
};

} // namespace ahs
