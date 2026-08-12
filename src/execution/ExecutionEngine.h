#pragma once

#include <map>

#include "../core/Task.h"
#include "../workload/Workload.h"
#include "ExecutionResult.h"
#include "SimulationClock.h"

namespace ahs {

/*
 * ExecutionEngine
 *
 * Phase 4 responsibility:
 * - deterministic single-CPU execution simulation
 * - CPU phase execution
 * - I/O waiting and completion
 * - task arrival
 * - task state progression
 * - execution trace generation
 * - CPU busy/idle accounting
 *
 * IMPORTANT:
 * This class does not implement the final AHS-RTOS scheduler.
 *
 * Phase 4 uses a temporary deterministic baseline dispatch rule:
 * the READY task with the lowest task ID is selected whenever
 * the simulated CPU becomes available.
 *
 * Phase 5 will introduce the Scheduler abstraction and replace
 * this baseline dispatch decision with actual scheduling algorithms.
 *
 * Event ordering at the same simulation time:
 *
 * 1. CPU phase completion
 * 2. Task arrivals
 * 3. I/O completions
 * 4. Dispatch
 */
class ExecutionEngine {
public:
    explicit ExecutionEngine(const Workload& workload);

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
};

} // namespace ahs