#include "RoundRobinScheduler.h"
#include <set>
#include <stdexcept>

namespace ahs {

RoundRobinScheduler::RoundRobinScheduler(int quantum, bool dynamicQuantum)
    : quantum_(quantum), dynamicQuantum_(dynamicQuantum) {
    if (!dynamicQuantum && quantum <= 0) {
        throw std::invalid_argument("Round Robin quantum must be positive");
    }
}

std::string RoundRobinScheduler::name() const {
    return dynamicQuantum_ ? "Dynamic Quantum Round Robin" : "RoundRobin";
}

int RoundRobinScheduler::getQuantum() const {
    return dynamicQuantum_ ? 0 : quantum_;
}

int RoundRobinScheduler::dispatchQuantum(
    std::size_t, const std::vector<const Task*>& eligibleTasks) const {
    if (!dynamicQuantum_) return quantum_;
    std::vector<int> bursts;
    for (const Task* task : eligibleTasks) {
        if (task && task->getState() == TaskState::READY) {
            bursts.push_back(task->getCurrentPhaseRemainingTime());
        }
    }
    if (bursts.empty()) return 0;
    // Lower median of the remaining CPU bursts, including the chosen task.
    auto median = bursts.begin() + (bursts.size() - 1) / 2;
    std::nth_element(bursts.begin(), median, bursts.end());
    return *median;
}

const Task* RoundRobinScheduler::selectNextTask(
    const std::vector<const Task*>& eligibleTasks) const {

    // Build a fast lookup set for the current eligible tasks.
    std::set<const Task*> eligibleSet;
    for (const Task* t : eligibleTasks) {
        if (t != nullptr && t->getState() == TaskState::READY) {
            eligibleSet.insert(t);
        }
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

    // Eligibility can be a per-core subset. Keep the positions of tasks
    // owned by other cores so a later transfer doesn't lose their order.
    const auto next = std::find_if(queue_.begin(), queue_.end(), [&](const Task* task) {
        return eligibleSet.contains(task);
    });
    if (next == queue_.end()) return nullptr;
    const Task* selected = *next;
    queue_.erase(next);
    return selected;
}

void RoundRobinScheduler::onTaskReady(const Task* task) const {
    if (!task) return;
    // A task may have been dispatched by another core since it last joined
    // this queue. Its current READY transition determines its new position.
    std::erase(queue_, task);
    queue_.push_back(task);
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
