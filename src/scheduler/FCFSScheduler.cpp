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
        // Earliest arrival first; lowest ID as tie-breaker.
        if (task->getArrivalTime() < selected->getArrivalTime()) {
            selected = task;
        } else if (task->getArrivalTime() == selected->getArrivalTime() &&
                   task->getId() < selected->getId()) {
            selected = task;
        }
    }

    return selected;
}

} // namespace ahs
