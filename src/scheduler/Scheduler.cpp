#include "Scheduler.h"

namespace ahs {

std::string LowestTaskIdScheduler::name() const {
    return "LowestTaskId";
}

const Task* LowestTaskIdScheduler::selectNextTask(const std::vector<const Task*>& eligibleTasks) const {
    const Task* selected = nullptr;
    for (const Task* task : eligibleTasks) {
        if (task == nullptr) {
            continue;
        }
        if (task->getState() != TaskState::READY) {
            continue;
        }
        if (selected == nullptr || task->getId() < selected->getId()) {
            selected = task;
        }
    }
    return selected;
}

} // namespace ahs