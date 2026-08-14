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
        // Earliest absolute deadline first. The relevant EDF key is the
        // absolute deadline = arrival/release time + relative deadline, so
        // a later arrival never wins merely because its relative deadline is
        // smaller. The sum is computed in wide arithmetic so extreme values
        // cannot overflow.
        const long long deadline =
            static_cast<long long>(task->getArrivalTime()) +
            static_cast<long long>(task->getDeadline());
        const long long selectedDeadline =
            static_cast<long long>(selected->getArrivalTime()) +
            static_cast<long long>(selected->getDeadline());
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
