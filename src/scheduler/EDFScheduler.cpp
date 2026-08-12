#include "EDFScheduler.h"

namespace ahs {

std::string EDFScheduler::name() const {
    return "EDF";
}

const Task* EDFScheduler::selectNextTask(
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
        // Earliest deadline first.
        if (task->getDeadline() < selected->getDeadline()) {
            selected = task;
        } else if (task->getDeadline() == selected->getDeadline()) {
            // Tie-break: lowest task ID.
            if (task->getId() < selected->getId()) {
                selected = task;
            }
        }
    }

    return selected;
}

} // namespace ahs
