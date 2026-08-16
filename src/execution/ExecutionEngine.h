#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <vector>

#include "../core/Task.h"
#include "../scheduler/Scheduler.h"
#include "../scheduler/LoadBalancer.h"
#include "../scheduler/GlobalReadyQueue.h"
#include "../workload/Workload.h"
#include "ExecutionResult.h"
#include "SimulationClock.h"
#include "Core.h"
#include "../scheduler/PerCoreReadyQueue.h"

namespace ahs {

// Phase 9: upper bound on the number of simulated CPU cores. A core count
// above this limit is rejected by the ExecutionEngine as unreasonable.
constexpr std::size_t kMaxSimulatedCores = 64;

/*
 * ExecutionEngine
 *
 * Responsibility:
 * - deterministic N-core CPU execution simulation (1 core by default)
 * - CPU phase execution on the assigned core
 * - I/O waiting and completion
 * - task arrival
 * - task state progression
 * - per-core execution trace generation
 * - per-core busy/idle accounting
 *
 * The engine does NOT make scheduling decisions. Whenever a simulated core
 * becomes free and tasks are READY, the engine asks its Scheduler which task
 * should execute next and dispatches the returned task. Scheduler-specific
 * logic never lives inside this class.
 *
 * Multi-core dispatch rule (deterministic):
 *  - free cores are filled in ascending core-ID order
 *  - for each free core, the Scheduler selects the next task from the READY
 *    set; the chosen task is removed from the READY set before the next core
 *    is filled, so a workload with more READY tasks than free cores receives
 *    exactly one scheduler decision per core
 *  - a task never runs concurrently on more than one core
 *
 * Phase 15 adaptive load balancing (enableAdaptiveBalancing == true):
 *  - READY tasks are placed into REAL per-core ready queues:
 *      initial placement: taskId % coreCount
 *      preempted tasks:   back to the queue of their owning core
 *      I/O completions:   into the queue of their owning core
 *  - each event step performs a balancing pass BEFORE dispatch: a queued
 *    READY task is migrated from the most loaded core to the least loaded
 *    core whenever the imbalance exceeds the LoadBalancer threshold and the
 *    move does not overshoot the load difference (2 * remaining <= difference;
 *    equal-size moves that fully balance the cores are allowed)
 *  - a free core whose own queue is empty may STEAL a queued READY task from
 *    the most loaded non-empty core
 *  - every migration/stealing decision is executed against the real queues
 *    (remove from source queue, insert once into destination queue, update
 *    task ownership), recorded as TASK_MIGRATED / TASK_STOLEN trace events,
 *    counted in the ExecutionResult, and logged as an explainable decision
 *  - a task is present in exactly one queue (or running/blocked/completed);
 *    queue ownership is never duplicated or lost
 *
 * Phase 16 global scheduling (enableGlobalScheduling == true):
 *  - ALL READY tasks are placed into ONE shared global ready queue
 *    (arrivals, preempted tasks, I/O completions all enqueue there)
 *  - every free core draws its next task from that single global queue via
 *    the Scheduler's core-aware selection (G-EDF with the EDFScheduler)
 *  - a selected task is removed from the global queue before the next core
 *    is filled, so no two cores can ever run the same task
 *  - when a task resumes on a different core than the one it last ran on,
 *    the move is a REAL cross-core migration: TASK_MIGRATED trace event,
 *    per-core migration counter, and an explainable decision line
 *  - every dispatch is logged as an explainable global scheduling decision
 *  - global queue statistics (max length, total enqueues) are tracked
 *  - global scheduling and Phase 15 adaptive balancing are mutually
 *    exclusive (adapters throw std::invalid_argument when both are set)
 *
 * A single core count of 1 reproduces the Phase 4-8 single-CPU execution
 * model exactly (same trace order, same events, same totals).
 *
 * Event ordering at the same simulation time:
 *
 * 1. CPU phase completions (cores ascending)
 * 2. Quantum preemptions (cores ascending)
 * 3. Task arrivals
 * 4. I/O completions
 * 5. Dispatch of tasks selected by the Scheduler to free cores
 */
class ExecutionEngine {
public:
    /*
     * Construct an execution engine.
     *
     * enableAdaptiveBalancing activates the Phase 15 adaptive load balancing
     * and work stealing layer (multi-core only). It is OFF by default so all
     * existing Phase 1-14 executions are bit-identical to their previous
     * behavior. imbalanceThreshold is the relative load-difference threshold
     * used by the LoadBalancer (must be in (0, 1); 0.25 by default, matching
     * the project's existing work-stealing convention).
     *
     * enableGlobalScheduling activates the Phase 16 global multiprocessor
     * scheduling layer: one shared global ready queue for all cores and
     * G-EDF selection (mandatory global semantics regardless of core count).
     * It is OFF by default so all existing phases are bit-identical.
     * enableAdaptiveBalancing and enableGlobalScheduling are mutually
     * exclusive; enabling both throws std::invalid_argument.
     */
    ExecutionEngine(const Workload& workload,
                    std::unique_ptr<Scheduler> scheduler,
                    std::size_t coreCount = 1,
                    bool enableAdaptiveBalancing = false,
                    double imbalanceThreshold = 0.25,
                    bool enableGlobalScheduling = false);

    /*
     * Run a deterministic simulation from the beginning.
     *
     * The original workload is not modified. Each execution uses
     * an independent copy of the task templates.
     */
    [[nodiscard]] ExecutionResult run() const;

    // Number of simulated cores configured for this engine.
    [[nodiscard]] std::size_t coreCount() const noexcept;

    // Whether the Phase 15 adaptive balancing layer is enabled.
    [[nodiscard]] bool adaptiveBalancingEnabled() const noexcept;

    // Whether the Phase 16 global scheduling layer is enabled.
    [[nodiscard]] bool globalSchedulingEnabled() const noexcept;

private:
    // Original task templates used to create fresh simulation state.
    std::map<int, Task> templates_;
    // Scheduling policy; the engine only queries it for dispatch decisions.
    std::unique_ptr<Scheduler> scheduler_;
    // Number of simulated CPU cores.
    std::size_t coreCount_ = 1;
    // Per-core ready queues.  readyQueues_[i] is the ready queue for core i.
    mutable std::vector<PerCoreReadyQueue> readyQueues_;
    // Phase 15 adaptive load balancing / work stealing.
    bool adaptiveBalancing_ = false;
    std::unique_ptr<LoadBalancer> loadBalancer_;
    // Phase 16 global scheduling: one shared READY queue for all cores.
    bool globalScheduling_ = false;
    mutable GlobalReadyQueue globalQueue_;
};

} // namespace ahs