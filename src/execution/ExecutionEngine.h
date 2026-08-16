#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <vector>

#include "../core/Task.h"
#include "../scheduler/Scheduler.h"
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
    ExecutionEngine(const Workload& workload,
                    std::unique_ptr<Scheduler> scheduler,
                    std::size_t coreCount = 1);

    /*
     * Run a deterministic simulation from the beginning.
     *
     * The original workload is not modified. Each execution uses
     * an independent copy of the task templates.
     */
    [[nodiscard]] ExecutionResult run() const;

    // Number of simulated cores configured for this engine.
    [[nodiscard]] std::size_t coreCount() const noexcept;

private:
    // Original task templates used to create fresh simulation state.
    std::map<int, Task> templates_;
    // Scheduling policy; the engine only queries it for dispatch decisions.
    std::unique_ptr<Scheduler> scheduler_;
    // Number of simulated CPU cores.
    std::size_t coreCount_ = 1;
    // Per-core ready queues.  readyQueues_[i] is the ready queue for core i.
    mutable std::vector<PerCoreReadyQueue> readyQueues_;
};

} // namespace ahs