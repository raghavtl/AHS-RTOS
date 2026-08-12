#include "ExecutionEngine.h"

#include <algorithm>
#include <optional>
#include <set>
#include <stdexcept>

namespace ahs {

ExecutionEngine::ExecutionEngine(
    const Workload& workload,
    std::unique_ptr<Scheduler> scheduler) {

    if (!scheduler) {
        throw std::invalid_argument(
            "scheduler must not be null"
        );
    }

    scheduler_ = std::move(scheduler);

    std::set<int> seen;

    for (const auto& task : workload) {
        if (!seen.insert(task.getId()).second) {
            throw std::logic_error("duplicate task ID in workload");
        }

        if (!task.hasMorePhases()) {
            throw std::logic_error("task has no phases");
        }

        templates_.emplace(task.getId(), task);
    }
}

ExecutionResult ExecutionEngine::run() const {
    SimulationClock clock;

    // Work on copies so that running the same workload multiple times
    // always starts from the original task state.
    auto tasks = templates_;

    ExecutionResult result;
    result.setTaskCount(tasks.size());

    // Arrival time -> task IDs
    std::map<int, std::vector<int>> arrivals;

    for (const auto& [id, task] : tasks) {
        arrivals[task.getArrivalTime()].push_back(id);
    }

    // READY task IDs that the Scheduler may choose from.
    std::set<int> ready;

    // Only one simulated CPU exists in Phase 6.
    std::optional<int> running;
    std::optional<int> runningEnd;

    // Phase 6: preemption support for Round-Robin and future preemptive schedulers.
    std::optional<int> preemptionTime;

    // I/O completion time -> task ID
    std::multimap<int, int> ioCompletions;

    int lastEventTime = 0;

    for (;;) {
        std::optional<int> nextArrival =
            arrivals.empty()
                ? std::optional<int>{}
                : std::optional<int>(arrivals.begin()->first);

        std::optional<int> nextIo =
            ioCompletions.empty()
                ? std::optional<int>{}
                : std::optional<int>(ioCompletions.begin()->first);

        // Determine the next meaningful simulation event.
        std::optional<int> nextTime = runningEnd;

        if (preemptionTime.has_value() &&
            (!nextTime.has_value() || *preemptionTime < *nextTime)) {
            nextTime = preemptionTime;
        }

        if (nextArrival.has_value() &&
            (!nextTime.has_value() || *nextArrival < *nextTime)) {
            nextTime = nextArrival;
        }

        if (nextIo.has_value() &&
            (!nextTime.has_value() || *nextIo < *nextTime)) {
            nextTime = nextIo;
        }

        if (!nextTime.has_value()) {
            break;
        }

        const int t = *nextTime;

        // If no task is running, the CPU is idle until the next event.
        if (t > lastEventTime && !running.has_value()) {
            result.addCpuIdleTime(t - lastEventTime);

            result.addTraceEvent(
                TraceEvent{
                    std::nullopt,
                    EventType::CPU_IDLE,
                    lastEventTime,
                    t,
                    std::nullopt
                }
            );
        }

        clock.advanceTo(t);

        /*
         * Event order at the same logical time:
         *
         * 1. CPU completion
         * 2. Preemption (quantum expired)
         * 3. Task arrivals
         * 4. I/O completion
         * 5. Dispatch
         */

        // ------------------------------------------------------------
        // 1. CPU PHASE COMPLETION
        // ------------------------------------------------------------
        if (running.has_value() &&
            runningEnd.has_value() &&
            *runningEnd == t) {

            const int id = *running;
            Task& task = tasks.at(id);

            const int burst = task.getCurrentPhaseRemainingTime();

            task.execute(burst);

            result.addCpuBusyTime(burst);

            result.addTraceEvent(
                TraceEvent{
                    id,
                    EventType::CPU_COMPLETED,
                    t,
                    t,
                    TaskState::RUNNING
                }
            );

            task.advancePhase();

            // No more phases -> task completed.
            if (!task.hasMorePhases()) {

                result.addTraceEvent(
                    TraceEvent{
                        id,
                        EventType::TASK_COMPLETED,
                        t,
                        t,
                        TaskState::COMPLETED
                    }
                );

                result.setCompletionTime(id, t);

                running.reset();
                runningEnd.reset();
                preemptionTime.reset();
            }

            // Next phase is I/O.
            else if (task.getCurrentPhase().type == PhaseType::IO) {

                task.setState(TaskState::WAITING_IO);

                result.addTraceEvent(
                    TraceEvent{
                        id,
                        EventType::IO_STARTED,
                        t,
                        t,
                        TaskState::WAITING_IO
                    }
                );

                const int ioDuration =
                    task.getCurrentPhaseRemainingTime();

                ioCompletions.emplace(t + ioDuration, id);

                running.reset();
                runningEnd.reset();
                preemptionTime.reset();
            }

            // Next phase is another CPU phase.
            else {

                // Consecutive CPU phases continue execution
                // without releasing the simulated CPU.
                result.addTraceEvent(
                    TraceEvent{
                        id,
                        EventType::CPU_STARTED,
                        t,
                        t,
                        TaskState::RUNNING
                    }
                );

                runningEnd =
                    t + task.getCurrentPhaseRemainingTime();

                // Recalculate preemption for the new CPU phase.
                const int quantum = scheduler_->getQuantum();
                const int remaining = task.getCurrentPhaseRemainingTime();
                if (quantum > 0 && quantum < remaining) {
                    preemptionTime = t + quantum;
                } else {
                    preemptionTime.reset();
                }
            }
        }

        // ------------------------------------------------------------
        // 2. PREEMPTION (quantum expired)
        // ------------------------------------------------------------
        if (preemptionTime.has_value() &&
            *preemptionTime == t &&
            running.has_value()) {

            const int id = *running;
            Task& task = tasks.at(id);

            const int quantum = scheduler_->getQuantum();

            // Execute the task for the quantum (it must be < remaining
            // because runningEnd was computed from the full remaining time
            // and preemptionTime was set only when quantum < remaining).
            task.execute(quantum);

            result.addCpuBusyTime(quantum);

            result.addTraceEvent(
                TraceEvent{
                    id,
                    EventType::PREEMPTED,
                    t,
                    t,
                    TaskState::RUNNING
                }
            );

            task.setState(TaskState::READY);

            result.addTraceEvent(
                TraceEvent{
                    id,
                    EventType::TASK_ARRIVED,
                    t,
                    t,
                    TaskState::READY
                }
            );

            ready.insert(id);

            // Notify the scheduler so it can update internal ordering.
            scheduler_->onTaskPreempted(&task);

            running.reset();
            runningEnd.reset();
            preemptionTime.reset();
        }

        // ------------------------------------------------------------
        // 3. TASK ARRIVALS
        // ------------------------------------------------------------
        if (nextArrival.has_value() &&
            *nextArrival == t) {

            for (int id : arrivals[t]) {

                Task& task = tasks.at(id);

                task.setState(TaskState::READY);

                result.addTraceEvent(
                    TraceEvent{
                        id,
                        EventType::TASK_ARRIVED,
                        t,
                        t,
                        TaskState::READY
                    }
                );

                // A newly arrived task should normally begin with
                // a CPU phase.
                if (task.getCurrentPhase().type == PhaseType::CPU) {

                    ready.insert(id);
                }

                // Defensive support for a workload beginning with I/O.
                else {

                    task.setState(TaskState::RUNNING);
                    task.setState(TaskState::WAITING_IO);

                    result.addTraceEvent(
                        TraceEvent{
                            id,
                            EventType::IO_STARTED,
                            t,
                            t,
                            TaskState::WAITING_IO
                        }
                    );

                    const int ioDuration =
                        task.getCurrentPhaseRemainingTime();

                    ioCompletions.emplace(
                        t + ioDuration,
                        id
                    );
                }
            }

            arrivals.erase(t);
        }

        // ------------------------------------------------------------
        // 4. I/O COMPLETIONS
        // ------------------------------------------------------------
        if (nextIo.has_value() &&
            *nextIo == t) {

            auto range = ioCompletions.equal_range(t);

            std::vector<int> ids;

            for (auto it = range.first;
                 it != range.second;
                 ++it) {

                ids.push_back(it->second);
            }

            // Deterministic ordering for simultaneous I/O completions.
            std::sort(ids.begin(), ids.end());

            for (int id : ids) {

                Task& task = tasks.at(id);

                task.execute(
                    task.getCurrentPhaseRemainingTime()
                );

                task.advancePhase();

                /*
                 * IMPORTANT:
                 *
                 * I/O has now completed.
                 *
                 * If the next phase is CPU, the task becomes READY.
                 * Therefore IO_COMPLETED must report READY rather than
                 * WAITING_IO.
                 */
                if (!task.hasMorePhases()) {

                    // Defensive case: I/O was the final phase.
                    result.addTraceEvent(
                        TraceEvent{
                            id,
                            EventType::IO_COMPLETED,
                            t,
                            t,
                            TaskState::COMPLETED
                        }
                    );

                    result.addTraceEvent(
                        TraceEvent{
                            id,
                            EventType::TASK_COMPLETED,
                            t,
                            t,
                            TaskState::COMPLETED
                        }
                    );

                    result.setCompletionTime(id, t);
                }

                else if (task.getCurrentPhase().type == PhaseType::IO) {

                    // Consecutive I/O phases are supported.
                    task.setState(TaskState::WAITING_IO);

                    result.addTraceEvent(
                        TraceEvent{
                            id,
                            EventType::IO_COMPLETED,
                            t,
                            t,
                            TaskState::WAITING_IO
                        }
                    );

                    result.addTraceEvent(
                        TraceEvent{
                            id,
                            EventType::IO_STARTED,
                            t,
                            t,
                            TaskState::WAITING_IO
                        }
                    );

                    const int ioDuration =
                        task.getCurrentPhaseRemainingTime();

                    ioCompletions.emplace(
                        t + ioDuration,
                        id
                    );
                }

                else {

                    // I/O is complete and the next phase is CPU.
                    task.setState(TaskState::READY);

                    // The trace must reflect the actual post-I/O state.
                    result.addTraceEvent(
                        TraceEvent{
                            id,
                            EventType::IO_COMPLETED,
                            t,
                            t,
                            TaskState::READY
                        }
                    );

                    ready.insert(id);
                }
            }

            ioCompletions.erase(t);
        }

        // ------------------------------------------------------------
        // 5. DISPATCH
        // ------------------------------------------------------------
        if (!running.has_value() &&
            !ready.empty()) {

            /*
             * Phase 5: the dispatch decision is delegated to the Scheduler.
             *
             * The engine builds the set of READY candidate tasks and asks
             * the Scheduler which task should execute next. The engine
             * then dispatches the returned task; it never applies a
             * scheduling policy of its own.
             */
            std::vector<const Task*> eligible;
            eligible.reserve(ready.size());

            for (int id : ready) {
                eligible.push_back(&tasks.at(id));
            }

            const Task* chosen =
                scheduler_->selectNextTask(eligible);

            if (chosen == nullptr) {
                throw std::logic_error(
                    "scheduler returned no task while READY tasks exist"
                );
            }

            const int id = chosen->getId();

            if (!ready.contains(id) ||
                chosen->getState() != TaskState::READY) {
                throw std::logic_error(
                    "scheduler selected a task that is not READY"
                );
            }

            ready.erase(id);

            Task& task = tasks.at(id);

            task.setState(TaskState::RUNNING);

            running = id;

            runningEnd =
                t + task.getCurrentPhaseRemainingTime();

            result.addTraceEvent(
                TraceEvent{
                    id,
                    EventType::CPU_STARTED,
                    t,
                    t,
                    TaskState::RUNNING
                }
            );

            // Phase 6: schedule preemption if the scheduler uses a quantum.
            const int quantum = scheduler_->getQuantum();
            const int remaining = task.getCurrentPhaseRemainingTime();
            if (quantum > 0 && quantum < remaining) {
                preemptionTime = t + quantum;
            }
        }

        lastEventTime = t;
    }

    result.setTotalTime(clock.now());

    return result;
}

} // namespace ahs