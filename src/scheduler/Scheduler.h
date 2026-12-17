#pragma once

#include <optional>
#include <string>
#include <vector>
#include "../core/Task.h"

namespace ahs {

/*
 * Scheduler
 *
 * Phase 5 scheduling abstraction.
 *
 * A Scheduler is responsible for ONE decision: which READY task should
 * execute next on the simulated CPU. It performs no execution, does not
 * advance time, and does not mutate any task.
 *
 * The ExecutionEngine asks the Scheduler whenever the CPU becomes free
 * and at least one task is READY.
 *
 * Future policies (FCFS, SJF, Round Robin, EDF, RM, Priority, Adaptive)
 * are NOT implemented in Phase 5. They can be added later as new
 * Scheduler subclasses without modifying the ExecutionEngine.
 */
class Scheduler {
public:
    virtual ~Scheduler() = default;

    // Human-readable name of the policy, used for identification only.
    [[nodiscard]] virtual std::string name() const = 0;

    /*
     * Select the next task to execute from eligibleTasks.
     *
     * Contract:
     *  - eligibleTasks lists candidate tasks supplied by the engine.
     *  - Only tasks in TaskState::READY are eligible; every other state
     *    (NEW, RUNNING, WAITING_IO, COMPLETED) is ignored.
     *  - Null entries are ignored.
     *  - The decision must be deterministic: identical input produces
     *    the same selection on every call.
     *  - The scheduler must not modify any task state.
     *
     * Returns nullptr when no eligible task exists.
     */
    [[nodiscard]] virtual const Task* selectNextTask(const std::vector<const Task*>& eligibleTasks) const = 0;

    /*
     * Core-aware task selection (Phase 13).
     *
     * Select the next task for a specific core. The default implementation
     * ignores coreId and delegates to selectNextTask(), preserving backward
     * compatibility for single-core schedulers.  MultiCoreScheduler overrides
     * this to dispatch using the per-core policy assigned to coreId.
     */
    [[nodiscard]] virtual const Task* selectNextTaskForCore(
        const std::vector<const Task*>& eligibleTasks,
        std::size_t coreId) const {
        return selectNextTask(eligibleTasks);
    }

    /*
     * Time quantum for Round-Robin style preemption.
     *
     * Returns 0 (no preemption) by default. Override in preemptive
     * schedulers such as RoundRobinScheduler.
     *
     * When quantum > 0, the ExecutionEngine preempts the running task
     * after quantum simulation-time units and calls onTaskPreempted().
     */
    [[nodiscard]] virtual int getQuantum() const { return 0; }

    virtual int quantumForCore(std::size_t) const { return getQuantum(); }
    virtual int dispatchQuantum(std::size_t core,
                                const std::vector<const Task*>&) const {
        return quantumForCore(core);
    }
    virtual std::string policyNameForCore(std::size_t) const { return name(); }
    virtual std::string activeDispatchPolicy(std::size_t) const { return {}; }

    // Smaller rank wins. Equal ranks never displace a running task.
    virtual std::optional<long long> preemptionRank(const Task&, std::size_t) const { return std::nullopt; }
    virtual bool sharedPreemptionOrder() const { return true; }
    virtual void reset() const {}

    /*
     * Notification: a task was preempted by the engine after its quantum
     * expired.  The default implementation does nothing.  Schedulers that
     * maintain internal ordering (e.g. Round Robin) should override this
     * to update their state.
     */
    virtual void onTaskReady([[maybe_unused]] const Task* task) const {}
    virtual void onTaskPreempted([[maybe_unused]] const Task* task) const {}
};

/*
 * LowestTaskIdScheduler
 *
 * TEMPORARY Phase-5 baseline scheduler. Picks the READY task with the
 * lowest task ID.
 *
 * This exists ONLY to validate the Scheduler abstraction and to preserve
 * the deterministic dispatch order established in Phase 4. It is NOT
 * FCFS, SJF, Round Robin, EDF, RM, or any other real scheduling policy.
 */
class LowestTaskIdScheduler : public Scheduler {
public:
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] const Task* selectNextTask(const std::vector<const Task*>& eligibleTasks) const override;
};

} // namespace ahs
