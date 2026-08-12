#pragma once

#include <map>
#include <memory>

#include "../core/Task.h"
#include "../scheduler/Scheduler.h"
#include "../workload/Workload.h"
#include "ExecutionResult.h"
#include "SimulationClock.h"

namespace ahs {

/*
 * ExecutionEngine
 *
 * Responsibility:
 * - deterministic single-CPU execution simulation
 * - CPU phase execution
 * - I/O waiting and completion
 * - task arrival
 * - task state progression
 * - execution trace generation
 * - CPU busy/idle accounting
 *
 * The engine does NOT make scheduling decisions. Whenever the simulated
 * CPU becomes free and tasks are READY, the engine asks its Scheduler
 * which task should execute next and dispatches the returned task.
 * Scheduler-specific logic never lives inside this class.
 *
 * Event ordering at the same simulation time:
 *
 * 1. CPU phase completion
 * 2. Task arrivals
 * 3. I/O completions
 * 4. Dispatch of the task selected by the Scheduler
 */
class ExecutionEngine {
public:
    ExecutionEngine(const Workload& workload, std::unique_ptr<Scheduler> scheduler);

    /*
     * Run a deterministic simulation from the beginning.
     *
     * The original workload is not modified. Each execution uses
     * an independent copy of the task templates.
     */
    [[nodiscard]] ExecutionResult run() const;

private:
    // Original task templates used to create fresh simulation state.
    std::map<int, Task> templates_;
    // Scheduling policy; the engine only queries it for dispatch decisions.
    std::unique_ptr<Scheduler> scheduler_;
};

} // namespace ahs