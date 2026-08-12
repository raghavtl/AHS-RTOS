#include "PriorityScheduler.h"

namespace ahs {

std::string PriorityScheduler::name() const {
    return "Priority";
}

const Task* PriorityScheduler::selectNextTask(
    const std::vector<const Task*>& eligibleTasks) const {

    const Task* selected = nullptr;

    for (const Task* task : eligibleTasks) {
        if (task == nullptr) {
            continue;
        }
        if (task->getState() != TaskState::READY) {
            continue;
        }
        if (selected == nullptr) {
            selected = task;
            continue;
        }
        // Higher numeric priority = higher priority.
        if (task->getPriority() > selected->getPriority()) {
            selected = task;
        } else if (task->getPriority() == selected->getPriority()) {
            // Tie-break: earliest arrival, then lowest ID.
            if (task->getArrivalTime() < selected->getArrivalTime() ||
                (task->getArrivalTime() == selected->getArrivalTime() &&
                 task->getId() < selected->getId())) {
                selected = task;
            }
        }
    }

    return selected;
}

} // namespace ahs
