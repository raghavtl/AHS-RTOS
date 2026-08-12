#pragma once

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