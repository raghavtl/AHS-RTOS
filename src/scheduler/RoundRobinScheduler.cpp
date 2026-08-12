#include "RoundRobinScheduler.h"
#include <set>

namespace ahs {

RoundRobinScheduler::RoundRobinScheduler(int quantum)
    : quantum_(quantum) {}

std::string RoundRobinScheduler::name() const {
    return "RoundRobin";
}

int RoundRobinScheduler::getQuantum() const {
    return quantum_;
}

const Task* RoundRobinScheduler::selectNextTask(
    const std::vector<const Task*>& eligibleTasks) const {

    // Build a fast lookup set for the current eligible tasks.
    std::set<const Task*> eligibleSet;
    for (const Task* t : eligibleTasks) {
        if (t != nullptr) {
            eligibleSet.insert(t);
        }
    }

    // Remove from queue any task no longer eligible.
    while (!queue_.empty() &&
           eligibleSet.find(queue_.front()) == eligibleSet.end()) {
        queue_.pop_front();
    }

    // Add new eligible tasks not already in the queue (sorted by
    // arrival time, then task ID for deterministic FIFO ordering).
    std::vector<const Task*> newcomers;
    for (const Task* task : eligibleTasks) {
        if (task == nullptr) continue;
        if (task->getState() != TaskState::READY) continue;
        if (std::find(queue_.begin(), queue_.end(), task) == queue_.end()) {
            newcomers.push_back(task);
        }
    }
    std::sort(newcomers.begin(), newcomers.end(),
              [](const Task* a, const Task* b) {
                  if (a->getArrivalTime() != b->getArrivalTime())
                      return a->getArrivalTime() < b->getArrivalTime();
                  return a->getId() < b->getId();
              });
    for (const Task* task : newcomers) {
        queue_.push_back(task);
    }

    if (queue_.empty()) {
        return nullptr;
    }

    const Task* selected = queue_.front();
    queue_.pop_front();
    return selected;
}

void RoundRobinScheduler::onTaskPreempted(const Task* task) const {
    // Move the preempted task to the back of the queue.
    auto it = std::find(queue_.begin(), queue_.end(), task);
    if (it != queue_.end()) {
        queue_.erase(it);
        queue_.push_back(task);
    }
}

} // namespace ahs
