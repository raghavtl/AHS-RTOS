#include "EDFScheduler.h"

#include <limits>

#include "../realtime/RealtimeTypes.h"

namespace ahs {

std::string EDFScheduler::name() const {
    return "EDF";
}

std::optional<long long> EDFScheduler::preemptionRank(const Task& task, std::size_t) const {
    return task.getDeadline() > 0 ? absoluteDeadline(task) : std::numeric_limits<long long>::max();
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
        // Earliest absolute deadline first. The relevant EDF key is the
        // absolute deadline = arrival/release time + relative deadline, so
        // a later arrival never wins merely because its relative deadline is
        // smaller. The sum is computed in wide arithmetic so extreme values
        // cannot overflow.
        const auto deadline = preemptionRank(*task, 0);
        const auto selectedDeadline = preemptionRank(*selected, 0);
        if (deadline < selectedDeadline) {
            selected = task;
        } else if (deadline == selectedDeadline) {
            // Tie-break (project convention): earliest arrival, then
            // lowest task ID.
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
