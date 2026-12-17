#include "RMScheduler.h"

#include <limits>

namespace ahs {

std::string RMScheduler::name() const {
    return "RM";
}

std::optional<long long> RMScheduler::preemptionRank(const Task& task, std::size_t) const {
    return task.getPeriod() > 0 ? task.getPeriod() : std::numeric_limits<long long>::max();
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
        const auto period = preemptionRank(*task, 0);
        const auto selectedPeriod = preemptionRank(*selected, 0);
        if (period < selectedPeriod) {
            selected = task;
        } else if (period == selectedPeriod) {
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
