#include "ExecutionEngine.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <optional>
#include <set>
#include <stdexcept>

namespace ahs {

namespace {

int checkedTimeAdd(int time, int duration) {
    if (duration > std::numeric_limits<int>::max() - time) {
        throw std::overflow_error("simulation timing exceeds the supported integer range");
    }
    return time + duration;
}

} // namespace

ExecutionEngine::ExecutionEngine(
    const Workload& workload,
    std::unique_ptr<Scheduler> scheduler,
    std::size_t coreCount,
    bool enableAdaptiveBalancing,
    double imbalanceThreshold,
    bool enableGlobalScheduling) {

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

    if (enableAdaptiveBalancing && enableGlobalScheduling) {
        throw std::invalid_argument(
            "adaptive balancing and global scheduling are mutually exclusive"
        );
    }

    scheduler_ = std::move(scheduler);
    coreCount_ = coreCount;
    adaptiveBalancing_ = enableAdaptiveBalancing;
    if (adaptiveBalancing_) {
        loadBalancer_ = std::make_unique<LoadBalancer>(imbalanceThreshold);
    }
    globalScheduling_ = enableGlobalScheduling;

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

bool ExecutionEngine::globalSchedulingEnabled() const noexcept {
    return globalScheduling_;
}

ExecutionResult ExecutionEngine::run() const {
    SimulationClock clock;
    scheduler_->reset();

    // Work on copies so that running the same workload multiple times
    // always starts from the original task state.
    auto tasks = templates_;

    ExecutionResult result;
    result.setTaskCount(tasks.size());
    result.setCoreCount(coreCount_);
    for (std::size_t c = 0; c < coreCount_; ++c) {
        result.setCoreQuantum(c, scheduler_->quantumForCore(c));
        result.setCorePolicy(c, scheduler_->policyNameForCore(c));
    }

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

    std::vector<int> phaseStarted(coreCount_, 0);
    std::vector<int> sliceBudget(coreCount_, 0);
    auto startCpuPhase = [&](Core& core, const Task& task, int t) {
        const auto cid = core.id();
        const int remaining = task.getCurrentPhaseRemainingTime();
        const int budget = sliceBudget[cid];
        const auto expiry = budget > 0 && budget < remaining
            ? std::optional<int>(checkedTimeAdd(t, budget)) : std::nullopt;
        core.assign(task.getId(), checkedTimeAdd(t, remaining), expiry);
        phaseStarted[cid] = t;
    };
    auto recordCpuStart = [&](const Core& core, int t) {
        result.recordFirstCpuStart(*core.runningTask(), t);
        result.addTraceEvent({*core.runningTask(), EventType::CPU_STARTED,
                              t, t, TaskState::RUNNING, core.id(), std::nullopt,
                              sliceBudget[core.id()] > 0
                                  ? std::optional<int>(sliceBudget[core.id()]) : std::nullopt,
                              false, scheduler_->activeDispatchPolicy(core.id())});
    };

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

    // Phase 16 global scheduling state. When enabled, ALL READY tasks are
    // placed into ONE shared global queue and every free core draws its next
    // task from it. Global semantics apply even for a single core (the
    // decision log and queue stats remain meaningful).
    const bool global = globalScheduling_;
    result.queueMode_ = global ? "global" : adaptive ? "per_core" : coreCount_ == 1 ? "single" : "shared";
    std::map<int, int> lastCore;
    int maxReady = 0;
    int successfulEnqueues = 0;
    auto recordEnqueue = [&] {
        ++successfulEnqueues;
        maxReady = std::max(maxReady, static_cast<int>(ready.size()));
    };
    if (global) {
        globalQueue_.clear();
    }

    // Shared ready sets have no owner queue. Count actual CPU changes only
    // after a task has run at least once. Balanced queues record transfers
    // when ownership changes and must not count them again at dispatch.
    auto recordDispatchCore = [&](int id, int core, int time) {
        auto prior = lastCore.find(id);
        if (prior != lastCore.end() && prior->second != core) {
            result.addTraceEvent({id, EventType::TASK_MIGRATED, time, time,
                                  TaskState::READY, prior->second, core});
            result.addCoreMigration(core);
            if (global) {
                result.addGlobalDecision("T" + std::to_string(id) + " migrated Core " +
                    std::to_string(prior->second) + " -> Core " + std::to_string(core) +
                    " (G-EDF global ready queue)");
            }
        }
        lastCore[id] = core;
    };

    // I/O completion time -> task ID
    std::multimap<int, int> ioCompletions;

    int lastEventTime = 0;

    // Safety guard: the simulation event loop must terminate when all events
    // drain. This cap prevents a non-terminating loop from freezing the host.
    // For reference: 100 tasks x 100 events each x 4 cores = 40,000 events.
    constexpr std::size_t kMaxEventSteps = 100'000;
    constexpr std::size_t kMaxTraceEvents = 250'000;
    std::size_t eventStep = 0;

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

        if (++eventStep > kMaxEventSteps || result.trace().size() > kMaxTraceEvents) {
            throw std::length_error("simulation event limit exceeded");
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

        // Phase 16 global mode: EVERY task that becomes READY enters the
        // single shared global queue instead of a per-core queue. Called
        // for arrivals, quantum preemptions, and I/O completions alike.
        // Queue statistics count only successful insertions (READY state,
        // not already present), matching real queue contents.
        auto enqueueReady = [&](int id) {
            tasks.at(id).setReadyTime(t);
            scheduler_->onTaskReady(&tasks.at(id));
            if (!global) {
                enqueueOnOwner(id);
                recordEnqueue();
                return;
            }
            const std::size_t before = globalQueue_.size();
            globalQueue_.enqueue(&tasks.at(id));
            if (globalQueue_.size() == before + 1) {
                recordEnqueue();
            }
        };

        // Measure the instantaneous per-core load from the real queues:
        // running CPU remainder plus the queued READY CPU remainders.
        auto computeSamples = [&]() {
            std::vector<CoreLoadSample> samples;
            samples.reserve(coreCount_);
            for (std::size_t c = 0; c < coreCount_; ++c) {
                CoreLoadSample sample;
                sample.coreId = c;
                sample.queuedTasks =
                    static_cast<int>(readyQueues_[c].size());
                int pending = cores[c].isBusy() ? *cores[c].cpuCompletionTime() - t : 0;
                for (const Task* queued : readyQueues_[c].tasks()) {
                    pending = checkedTimeAdd(pending, queued->getCurrentPhaseRemainingTime());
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
            recordEnqueue();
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

        // Settle a running slice before releasing the core and requeueing.
        auto preempt = [&](Core& core, int executed, bool quantumExpired = false) {
            const int id = *core.runningTask();
            Task& task = tasks.at(id);
            task.execute(executed);
            core.recordBusy(executed);
            result.addCpuBusyTime(executed);
            result.addCoreBusyTime(core.id(), executed);
            result.addTraceEvent({id, EventType::PREEMPTED, t, t, TaskState::RUNNING,
                                  core.id(), std::nullopt, std::nullopt, quantumExpired});
            task.setState(TaskState::READY);
            ready.insert(id);
            enqueueReady(id);
            scheduler_->onTaskPreempted(&task);
            core.release();
        };
        std::vector<bool> continuing(coreCount_, false);
        std::vector<bool> expiredAtBoundary(coreCount_, false);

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

                ioCompletions.emplace(checkedTimeAdd(t, ioDuration), id);

                core.release();
            }

            // Next phase is another CPU phase.
            else {

                // Adjacent CPU phases consume the same Round Robin slice.
                const auto cid = core.id();
                core.release();
                if (sliceBudget[cid] > 0) {
                    sliceBudget[cid] -= burst;
                    expiredAtBoundary[cid] = sliceBudget[cid] == 0;
                }
                startCpuPhase(core, task, t);
                continuing[cid] = true;
            }
        }

        // 2. Settle quantum expirations before same-tick arrivals.
        for (Core& core : cores) {
            const auto cid = core.id();
            if (!core.isBusy()) continue;
            if (core.preemptionTime() == t || expiredAtBoundary[cid]) {
                preempt(core, t - phaseStarted[cid], true);
                continuing[cid] = false;
            }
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
                    enqueueReady(id);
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
                        checkedTimeAdd(t, ioDuration),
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
                        checkedTimeAdd(t, ioDuration),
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
                    enqueueReady(id);
                }
            }

            ioCompletions.erase(t);
        }

        // ------------------------------------------------------------
        // 4b. PHASE 15 BALANCING PASS (task migration)
        //
        // After all tasks have entered their per-core queues (arrivals,
        // preemptions, I/O completions) and before dispatch, migrate
        // queued READY tasks from the most loaded eligible source to the
        // least loaded core while a meaningful imbalance persists. Every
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

        // Higher-ranked arrivals and I/O returns may displace running CPU
        // work. Reserve the existing idle slots before comparing shared
        // READY tasks with the lowest-ranked running jobs.
        if (adaptive) {
            for (Core& core : cores) {
                if (!core.isBusy()) continue;
                const auto cid = core.id();
                const auto rank = scheduler_->preemptionRank(tasks.at(*core.runningTask()), cid);
                if (rank && std::any_of(readyQueues_[cid].tasks().begin(), readyQueues_[cid].tasks().end(),
                    [&](const Task* task) { return scheduler_->preemptionRank(*task, cid) < rank; })) {
                    preempt(core, t - phaseStarted[cid]);
                    continuing[cid] = false;
                }
            }
        } else if (!ready.empty() && scheduler_->sharedPreemptionOrder() &&
                   scheduler_->preemptionRank(tasks.at(*ready.begin()), 0)) {
            std::vector<long long> readyRanks;
            for (int id : ready) readyRanks.push_back(*scheduler_->preemptionRank(tasks.at(id), 0));
            std::sort(readyRanks.begin(), readyRanks.end());
            std::vector<std::pair<long long, int>> runningRanks;
            for (const Core& core : cores) {
                if (core.isBusy()) runningRanks.emplace_back(
                    *scheduler_->preemptionRank(tasks.at(*core.runningTask()), 0), core.id());
            }
            std::sort(runningRanks.rbegin(), runningRanks.rend());
            const auto idle = coreCount_ - runningRanks.size();
            for (std::size_t i = 0; i + idle < readyRanks.size() && i < runningRanks.size(); ++i) {
                const auto [rank, cid] = runningRanks[i];
                if (readyRanks[idle + i] >= rank) break;
                preempt(cores[cid], t - phaseStarted[cid]);
                continuing[cid] = false;
            }
        }
        for (const Core& core : cores) {
            if (continuing[core.id()]) recordCpuStart(core, t);
        }

        auto dispatch = [&](Core& core, Task& task, const std::vector<const Task*>& eligible) {
            sliceBudget[core.id()] = scheduler_->dispatchQuantum(core.id(), eligible);
            task.setState(TaskState::RUNNING);
            startCpuPhase(core, task, t);
            recordCpuStart(core, t);
        };

        // ------------------------------------------------------------
        // 5. DISPATCH
        // ------------------------------------------------------------
        std::vector<std::size_t> dispatchOrder(coreCount_);
        std::iota(dispatchOrder.begin(), dispatchOrder.end(), 0);
        if (adaptive) {
            // Give idle owners first access to their own work. Only the
            // remaining idle cores can steal from backlogged queues.
            std::stable_partition(dispatchOrder.begin(), dispatchOrder.end(), [&](std::size_t cid) {
                return !readyQueues_[cid].empty();
            });
        }
        for (std::size_t cid : dispatchOrder) {
            Core& core = cores[cid];
            if (core.isBusy()) {
                continue;
            }
            if (ready.empty()) {
                break;
            }

            // ------------------------------------------------------------
            // Phase 16 GLOBAL DISPATCH (G-EDF)
            //
            // Every free core draws from the single shared global READY
            // queue. The first free core that finds the global queue empty
            // leaves the remaining free cores idle (there is nothing left
            // to run on this event step). A selected task is removed from
            // the global queue before the next core is filled, so no two
            // cores can ever be dispatched the same task.
            // ------------------------------------------------------------
            if (global) {
                if (globalQueue_.empty()) {
                    break;
                }

                std::vector<const Task*> eligible;
                eligible.reserve(globalQueue_.size());
                for (const Task* queued : globalQueue_.tasks()) {
                    eligible.push_back(queued);
                }

                const Task* chosen =
                    scheduler_->selectNextTaskForCore(eligible, cid);

                if (chosen == nullptr) {
                    throw std::logic_error(
                        "scheduler returned no task while the global queue "
                        "is non-empty");
                }

                const int id = chosen->getId();

                if (!ready.contains(id) ||
                    chosen->getState() != TaskState::READY) {
                    throw std::logic_error(
                        "scheduler selected a task that is not READY");
                }

                if (globalQueue_.removeByTaskId(id) == nullptr) {
                    throw std::logic_error(
                        "scheduler selected a task not present in the "
                        "global queue");
                }

                recordDispatchCore(id, core.id(), t);
                ready.erase(id);

                dispatch(core, tasks.at(id), eligible);

                result.addGlobalDecision(
                    "Core " + std::to_string(cid) +
                    " -> T" + std::to_string(id) +
                    " (G-EDF: absolute deadline " +
                    (chosen->getDeadline() > 0
                        ? std::to_string(static_cast<long long>(chosen->getArrivalTime()) + chosen->getDeadline())
                        : std::string("none")) +
                    ", selected from " +
                    std::to_string(eligible.size()) +
                    " globally READY task(s))");
                continue;
            }

            // Phase 15 adaptive mode: dispatch exclusively from the core's
            // own ready queue. A free core with an empty queue first tries
            // to steal a queued READY task from the most loaded non-empty
            // core (a real queue transfer, not a report).
            if (adaptive) {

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

                dispatch(core, tasks.at(id), eligible);
                continue;
            }

            /*
             * The dispatch decision is delegated to the Scheduler.
             *
             * The engine builds the set of READY candidate tasks and asks
             * the Scheduler which task should execute next. Free cores are
             * filled in ascending core-ID order in shared mode; the Scheduler is asked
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

            recordDispatchCore(id, core.id(), t);
            ready.erase(id);

            dispatch(core, tasks.at(id), eligible);
        }

        lastEventTime = t;
    }

    result.setGlobalQueueStats(maxReady, successfulEnqueues);

    result.setTotalTime(clock.now());

    return result;
}

} // namespace ahs
