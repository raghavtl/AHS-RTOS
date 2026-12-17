#include "FCFSScheduler.h"

namespace ahs {

std::string FCFSScheduler::name() const {
    return "FCFS";
}

const Task* FCFSScheduler::selectNextTask(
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
        // Earliest entry into the current CPU-ready queue.
        if (task->getReadyTime() < selected->getReadyTime()) {
            selected = task;
        } else if (task->getReadyTime() == selected->getReadyTime() &&
                   task->getId() < selected->getId()) {
            selected = task;
        }
    }

    return selected;
}

} // namespace ahs
