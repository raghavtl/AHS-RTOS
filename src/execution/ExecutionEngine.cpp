#include "ExecutionEngine.h"

#include <algorithm>
#include <optional>
#include <set>
#include <stdexcept>

namespace ahs {

ExecutionEngine::ExecutionEngine(
    const Workload& workload,
    std::unique_ptr<Scheduler> scheduler,
    std::size_t coreCount,
    bool enableAdaptiveBalancing,
    double imbalanceThreshold) {

    if (!scheduler) {
        throw std::invalid_argument(
            "scheduler must not be null"
        );
    }

    if (coreCount == 0 || coreCount > kMaxSimulatedCores) {
        throw std::invalid_argument(
            "core count must be between 1 and kMaxSimulatedCores"
        );
    }

    scheduler_ = std::move(scheduler);
    coreCount_ = coreCount;
    adaptiveBalancing_ = enableAdaptiveBalancing;
    if (adaptiveBalancing_) {
        loadBalancer_ = std::make_unique<LoadBalancer>(imbalanceThreshold);
    }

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

std::size_t ExecutionEngine::coreCount() const noexcept {
    return coreCount_;
}

bool ExecutionEngine::adaptiveBalancingEnabled() const noexcept {
    return adaptiveBalancing_;
}

ExecutionResult ExecutionEngine::run() const {
    SimulationClock clock;

    // Work on copies so that running the same workload multiple times
    // always starts from the original task state.
    auto tasks = templates_;

    ExecutionResult result;
    result.setTaskCount(tasks.size());
    result.setCoreCount(coreCount_);

    // Arrival time -> task IDs
    std::map<int, std::vector<int>> arrivals;

    for (const auto& [id, task] : tasks) {
        arrivals[task.getArrivalTime()].push_back(id);
    }

    // READY task IDs that the Scheduler may choose from.
    std::set<int> ready;

    // One simulated CPU per configured core.
    std::vector<Core> cores;
    cores.reserve(coreCount_);
    for (std::size_t i = 0; i < coreCount_; ++i) {
        cores.emplace_back(static_cast<int>(i));
    }

    // Phase 15 adaptive load balancing state. When enabled, READY tasks are
    // placed into real per-core ready queues and every migration/stealing
    // decision is executed against those queues.
    const bool adaptive = adaptiveBalancing_ && coreCount_ > 1;
    std::map<int, int> owners;
    if (adaptive) {
        readyQueues_.clear();
        readyQueues_.resize(coreCount_);
        // Deterministic initial placement: taskId % coreCount (the same
        // round-robin idiom used by MultiCoreScheduler's task distribution).
        for (const auto& [id, task] : tasks) {
            owners[id] = static_cast<int>(id) % static_cast<int>(coreCount_);
        }
    }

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

        // Determine the next meaningful simulation event across all cores,
        // arrivals, and I/O completions.
        std::optional<int> nextTime;

        for (const Core& core : cores) {
            const std::optional<int> coreEvent = core.nextEventTime();
            if (coreEvent.has_value() &&
                (!nextTime.has_value() || *coreEvent < *nextTime)) {
                nextTime = coreEvent;
            }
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

        // ------------------------------------------------------------
        // Phase 15 adaptive-balancing helpers. Defined per event step so
        // they always observe the current simulation time and result.
        // ------------------------------------------------------------

        // Place a READY task into its owning core's ready queue.
        auto enqueueOnOwner = [&](int id) {
            if (!adaptive) {
                return;
            }
            const std::size_t owner = static_cast<std::size_t>(owners.at(id));
            readyQueues_[owner].enqueue(&tasks.at(id));
        };

        // Measure the instantaneous per-core load from the real queues:
        // queued READY tasks and their remaining CPU time.
        auto computeSamples = [&]() {
            std::vector<CoreLoadSample> samples;
            samples.reserve(coreCount_);
            for (std::size_t c = 0; c < coreCount_; ++c) {
                CoreLoadSample sample;
                sample.coreId = c;
                sample.queuedTasks =
                    static_cast<int>(readyQueues_[c].size());
                int pending = 0;
                for (const Task* queued : readyQueues_[c].tasks()) {
                    pending += queued->getCurrentPhaseRemainingTime();
                }
                sample.pendingCpu = pending;
                samples.push_back(sample);
            }
            return samples;
        };

        // Execute a validated balancing/stealing action against the real
        // per-core queues: remove the task from the source queue exactly
        // once, insert it into the destination queue exactly once, update
        // ownership, and record the trace event / counters / explanation.
        // Throws on any invariant violation (wrong state, missing task).
        auto executeBalancingAction = [&](const BalancingAction& action,
                                          EventType eventType) {
            if (action.taskId < 0 ||
                !ready.contains(action.taskId)) {
                throw std::logic_error(
                    "balancer selected a task that is not present in the READY set");
            }
            const Task* moved =
                readyQueues_[action.sourceCore].removeByTaskId(action.taskId);
            if (moved == nullptr) {
                throw std::logic_error(
                    "balancer selected a task not present in the source queue");
            }
            const auto& task = tasks.at(action.taskId);
            if (task.getState() != TaskState::READY) {
                throw std::logic_error(
                    "balancer attempted to move a non-READY task");
            }
            owners[action.taskId] = static_cast<int>(action.destCore);
            readyQueues_[action.destCore].enqueue(&task);
            result.addTraceEvent(
                TraceEvent{
                    action.taskId,
                    eventType,
                    t,
                    t,
                    TaskState::READY,
                    static_cast<int>(action.sourceCore),
                    static_cast<int>(action.destCore)
                }
            );
            if (eventType == EventType::TASK_MIGRATED) {
                result.addCoreMigration(action.destCore);
            } else {
                result.addCoreSteal(action.destCore);
            }
            result.addBalancingDecision(action.reason);
        };

        // Cores without an assigned task are idle for the whole gap
        // [lastEventTime, t).
        if (t > lastEventTime) {
            for (Core& core : cores) {
                if (core.isBusy()) {
                    continue;
                }
                const int gap = t - lastEventTime;
                core.recordIdle(gap);
                result.addCpuIdleTime(gap);
                result.addCoreIdleTime(core.id(), gap);
                result.addTraceEvent(
                    TraceEvent{
                        std::nullopt,
                        EventType::CPU_IDLE,
                        lastEventTime,
                        t,
                        std::nullopt,
                        core.id()
                    }
                );
            }
        }

        clock.advanceTo(t);

        /*
         * Event order at the same logical time:
         *
         * 1. CPU completions (cores ascending)
         * 2. Preemption / quantum expiry (cores ascending)
         * 3. Task arrivals
         * 4. I/O completion
         * 5. Dispatch
         */

        // ------------------------------------------------------------
        // 1. CPU PHASE COMPLETIONS
        // ------------------------------------------------------------
        for (Core& core : cores) {
            if (!core.isBusy()) {
                continue;
            }
            if (!core.cpuCompletionTime().has_value() ||
                *core.cpuCompletionTime() != t) {
                continue;
            }

            const int id = *core.runningTask();
            Task& task = tasks.at(id);

            const int burst = task.getCurrentPhaseRemainingTime();

            task.execute(burst);

            core.recordBusy(burst);
            result.addCpuBusyTime(burst);
            result.addCoreBusyTime(core.id(), burst);

            result.addTraceEvent(
                TraceEvent{
                    id,
                    EventType::CPU_COMPLETED,
                    t,
                    t,
                    TaskState::RUNNING,
                    core.id()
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
                        TaskState::COMPLETED,
                        std::nullopt
                    }
                );

                result.setCompletionTime(id, t);

                core.release();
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
                        TaskState::WAITING_IO,
                        std::nullopt
                    }
                );

                const int ioDuration =
                    task.getCurrentPhaseRemainingTime();

                ioCompletions.emplace(t + ioDuration, id);

                core.release();
            }

            // Next phase is another CPU phase.
            else {

                // Consecutive CPU phases continue execution on the same
                // core without releasing it.
                result.addTraceEvent(
                    TraceEvent{
                        id,
                        EventType::CPU_STARTED,
                        t,
                        t,
                        TaskState::RUNNING,
                        core.id()
                    }
                );

                const int remaining =
                    task.getCurrentPhaseRemainingTime();
                const int quantum = scheduler_->getQuantum();

                const std::optional<int> preempt =
                    (quantum > 0 && quantum < remaining)
                        ? std::optional<int>(t + quantum)
                        : std::nullopt;

                // Release then re-assign so the Core assignment invariant
                // (at most one running task per core) is never violated.
                core.release();
                core.assign(id, t + remaining, preempt);
            }
        }

        // ------------------------------------------------------------
        // 2. PREEMPTION (quantum expired)
        // ------------------------------------------------------------
        for (Core& core : cores) {
            if (!core.isBusy()) {
                continue;
            }
            if (!core.preemptionTime().has_value() ||
                *core.preemptionTime() != t) {
                continue;
            }

            const int id = *core.runningTask();
            Task& task = tasks.at(id);

            const int quantum = scheduler_->getQuantum();

            // Execute the task for the quantum (it must be < remaining
            // because the burst end was computed from the full remaining
            // time and the preemption time was set only when
            // quantum < remaining).
            task.execute(quantum);

            core.recordBusy(quantum);
            result.addCpuBusyTime(quantum);
            result.addCoreBusyTime(core.id(), quantum);

            result.addTraceEvent(
                TraceEvent{
                    id,
                    EventType::PREEMPTED,
                    t,
                    t,
                    TaskState::RUNNING,
                    core.id()
                }
            );

            task.setState(TaskState::READY);

            result.addTraceEvent(
                TraceEvent{
                    id,
                    EventType::TASK_ARRIVED,
                    t,
                    t,
                    TaskState::READY,
                    std::nullopt
                }
            );

            ready.insert(id);

            // The preempted task returns to its owning core's queue
            // (Phase 15 adaptive mode).
            enqueueOnOwner(id);

            // Notify the scheduler so it can update internal ordering.
            scheduler_->onTaskPreempted(&task);

            core.release();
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
                        TaskState::READY,
                        std::nullopt
                    }
                );

                // A newly arrived task should normally begin with
                // a CPU phase.
                if (task.getCurrentPhase().type == PhaseType::CPU) {

                    ready.insert(id);
                    enqueueOnOwner(id);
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
                            TaskState::WAITING_IO,
                            std::nullopt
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
                            TaskState::COMPLETED,
                            std::nullopt
                        }
                    );

                    result.addTraceEvent(
                        TraceEvent{
                            id,
                            EventType::TASK_COMPLETED,
                            t,
                            t,
                            TaskState::COMPLETED,
                            std::nullopt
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
                            TaskState::WAITING_IO,
                            std::nullopt
                        }
                    );

                    result.addTraceEvent(
                        TraceEvent{
                            id,
                            EventType::IO_STARTED,
                            t,
                            t,
                            TaskState::WAITING_IO,
                            std::nullopt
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
                            TaskState::READY,
                            std::nullopt
                        }
                    );

                    ready.insert(id);
                    enqueueOnOwner(id);
                }
            }

            ioCompletions.erase(t);
        }

        // ------------------------------------------------------------
        // 4b. PHASE 15 BALANCING PASS (task migration)
        //
        // After all tasks have entered their per-core queues (arrivals,
        // preemptions, I/O completions) and before dispatch, migrate
        // queued READY tasks from the most loaded core to the least
        // loaded core while a meaningful imbalance persists. Every
        // migration is a real queue operation.
        // ------------------------------------------------------------
        if (adaptive && !ready.empty()) {
            const std::size_t maxMigrations = ready.size() + coreCount_;
            for (std::size_t step = 0; step < maxMigrations; ++step) {
                const auto samples = computeSamples();
                const BalancingAction action =
                    loadBalancer_->planBalancing(samples, readyQueues_);
                if (action.kind == BalancingAction::Kind::NONE) {
                    break;
                }
                executeBalancingAction(action, EventType::TASK_MIGRATED);
            }
        }

        // ------------------------------------------------------------
        // 5. DISPATCH
        // ------------------------------------------------------------
        for (Core& core : cores) {
            if (core.isBusy()) {
                continue;
            }
            if (ready.empty()) {
                break;
            }

            // Phase 15 adaptive mode: dispatch exclusively from the core's
            // own ready queue. A free core with an empty queue first tries
            // to steal a queued READY task from the most loaded non-empty
            // core (a real queue transfer, not a report).
            if (adaptive) {
                const std::size_t cid = static_cast<std::size_t>(core.id());

                if (readyQueues_[cid].empty()) {
                    const auto samples = computeSamples();
                    const BalancingAction action =
                        loadBalancer_->planSteal(cid, samples, readyQueues_);
                    if (action.kind != BalancingAction::Kind::NONE) {
                        executeBalancingAction(action, EventType::TASK_STOLEN);
                    }
                }

                if (readyQueues_[cid].empty()) {
                    continue;
                }

                std::vector<const Task*> eligible;
                eligible.reserve(readyQueues_[cid].size());
                for (const Task* queued : readyQueues_[cid].tasks()) {
                    eligible.push_back(queued);
                }

                const Task* chosen =
                    scheduler_->selectNextTaskForCore(eligible, cid);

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

                if (readyQueues_[cid].removeByTaskId(id) == nullptr) {
                    throw std::logic_error(
                        "scheduler selected a task not present in the core queue"
                    );
                }
                owners[id] = static_cast<int>(cid);
                ready.erase(id);

                Task& task = tasks.at(id);

                task.setState(TaskState::RUNNING);

                const int remaining =
                    task.getCurrentPhaseRemainingTime();
                const int quantum = scheduler_->getQuantum();

                const std::optional<int> preempt =
                    (quantum > 0 && quantum < remaining)
                        ? std::optional<int>(t + quantum)
                        : std::nullopt;

                core.assign(id, t + remaining, preempt);

                result.addTraceEvent(
                    TraceEvent{
                        id,
                        EventType::CPU_STARTED,
                        t,
                        t,
                        TaskState::RUNNING,
                        core.id()
                    }
                );
                continue;
            }

            /*
             * The dispatch decision is delegated to the Scheduler.
             *
             * The engine builds the set of READY candidate tasks and asks
             * the Scheduler which task should execute next. Free cores are
             * filled in ascending core-ID order; the Scheduler is asked
             * once per core, and each chosen task is removed from the
             * READY set before the next core is filled. The engine never
             * applies a scheduling policy of its own.
             */
            std::vector<const Task*> eligible;
            eligible.reserve(ready.size());

            for (int id : ready) {
                eligible.push_back(&tasks.at(id));
            }

            const Task* chosen =
                scheduler_->selectNextTaskForCore(eligible, core.id());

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

            const int remaining =
                task.getCurrentPhaseRemainingTime();
            const int quantum = scheduler_->getQuantum();

            const std::optional<int> preempt =
                (quantum > 0 && quantum < remaining)
                    ? std::optional<int>(t + quantum)
                    : std::nullopt;

            core.assign(id, t + remaining, preempt);

            result.addTraceEvent(
                TraceEvent{
                    id,
                    EventType::CPU_STARTED,
                    t,
                    t,
                    TaskState::RUNNING,
                    core.id()
                }
            );
        }

        lastEventTime = t;
    }

    result.setTotalTime(clock.now());

    return result;
}

} // namespace ahs