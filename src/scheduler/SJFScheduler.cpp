#include "SJFScheduler.h"

namespace ahs {

std::string SJFScheduler::name() const {
    return "SJF";
}

const Task* SJFScheduler::selectNextTask(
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
        const int taskBurst = task->getCurrentPhaseRemainingTime();
        const int selectedBurst = selected->getCurrentPhaseRemainingTime();
        if (taskBurst < selectedBurst) {
            selected = task;
        } else if (taskBurst == selectedBurst) {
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
