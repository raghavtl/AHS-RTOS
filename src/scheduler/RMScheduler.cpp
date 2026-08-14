#include "RMScheduler.h"

namespace ahs {

std::string RMScheduler::name() const {
    return "RM";
}

const Task* RMScheduler::selectNextTask(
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
        // Shorter period = higher fixed priority.
        if (task->getPeriod() < selected->getPeriod()) {
            selected = task;
        } else if (task->getPeriod() == selected->getPeriod()) {
            // Equal periods share the same RMS priority; resolve the tie
            // with the project convention: earliest arrival, then lowest
            // task ID.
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
