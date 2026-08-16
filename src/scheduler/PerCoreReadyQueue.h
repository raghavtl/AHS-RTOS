#pragma once

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <optional>
#include <vector>

#include "Scheduler.h"
#include "../core/Task.h"

namespace ahs {

// ============================================================================
// PerCoreReadyQueue
//
// A ready queue owned by a single simulated CPU core.
// Holds only READY tasks.  Task arrival / I/O completion places tasks
// into the correct core's queue.  Scheduler selection operates on this
// queue.  Operations are deterministic; empty queues are handled gracefully.
//
// Invariant: a task is present in at most one PerCoreReadyQueue at a time.
//=============================================================================

class PerCoreReadyQueue {
public:
    PerCoreReadyQueue() = default;

    // Return the number of READY tasks currently queued.
    [[nodiscard]] std::size_t size() const noexcept { return tasks_.size(); }

    // True when no READY tasks are queued.
    [[nodiscard]] bool empty() const noexcept { return tasks_.empty(); }

    // Enqueue a READY task into this core's queue.
    // If the task is not in TaskState::READY the call is a no-op.
    void enqueue(const Task* task) {
        if (task->getState() != TaskState::READY) return;
        // Duplicate prevention: already present?
        for (const auto* t : tasks_) {
            if (t->getId() == task->getId()) return;
        }
        tasks_.push_back(task);
        // Sort by (arrival time, task ID) for deterministic tie-breaking.
        std::sort(tasks_.begin(), tasks_.end(),
            [](const Task* a, const Task* b) {
                int64_t pa = static_cast<int64_t>(a->getArrivalTime());
                int64_t pb = static_cast<int64_t>(b->getArrivalTime());
                if (pa != pb) return pa < pb;
                return a->getId() < b->getId();
            });
    }

    // Dequeue the next READY task for this core.
    // Returns nullptr when the queue is empty.
    // The task is removed from the queue; the caller owns the pointer
    // (the engine still holds the task template, but state is mutated).
    [[nodiscard]] const Task* dequeue() {
        if (tasks_.empty()) return nullptr;
        const Task* selected = tasks_.front();
        tasks_.erase(tasks_.begin());
        return selected;
    }

    // Examine the front task without removing it.
    [[nodiscard]] const Task* peek() const noexcept {
        if (tasks_.empty()) return nullptr;
        return tasks_.front();
    }

    // Read-only access to the queued tasks, in deterministic order
    // (sorted by arrival time, then task ID). Used by the Phase 15
    // load balancer to inspect and select migration/stealing candidates.
    [[nodiscard]] const std::vector<const Task*>& tasks() const noexcept {
        return tasks_;
    }

    // Remove the task with the given ID from the queue and return it.
    // Returns nullptr when the task is not present. The queue stays
    // sorted (removal preserves order). Phase 15 migration/stealing
    // uses this to move a task between per-core queues exactly once.
    [[nodiscard]] const Task* removeByTaskId(int taskId) {
        for (auto it = tasks_.begin(); it != tasks_.end(); ++it) {
            if ((*it)->getId() == taskId) {
                const Task* removed = *it;
                tasks_.erase(it);
                return removed;
            }
        }
        return nullptr;
    }

    // Replace the entire queue contents (used when reinitializing a run).
    void clear() { tasks_.clear(); }

    // Replace the ordering predicate; useful for policy-specific sorting.
    void setOrdering() {
        std::sort(tasks_.begin(), tasks_.end(),
            [](const Task* a, const Task* b) {
                int64_t pa = static_cast<int64_t>(a->getArrivalTime());
                int64_t pb = static_cast<int64_t>(b->getArrivalTime());
                if (pa != pb) return pa < pb;
                return a->getId() < b->getId();
            });
    }

    // Report the arrival-time / ID key of the front task (for diagnostics).
    [[nodiscard]] std::pair<int64_t, int> frontKey() const noexcept {
        if (tasks_.empty()) return {0, 0};
        return {static_cast<int64_t>(tasks_.front()->getArrivalTime()),
                tasks_.front()->getId()};
    }

private:
    std::vector<const Task*> tasks_;
};

} // namespace ahs