#pragma once

#include "PerCoreReadyQueue.h"

namespace ahs {

// ============================================================================
// GlobalReadyQueue
//
// Phase 16: the single shared READY queue used by GLOBAL multiprocessor
// scheduling (G-EDF).
//
// A GlobalReadyQueue reuses PerCoreReadyQueue's mechanics exactly
// (deterministic ordering, duplicate prevention, READY-state gate, exact
// removal). The two names differ only in OWNERSHIP SCOPE:
//
//   - PerCoreReadyQueue (Phase 14/15): owned by ONE core; only that core's
//     scheduler decisions draw from it.
//   - GlobalReadyQueue (Phase 16): owned by the ExecutionEngine and shared
//     by ALL cores; every eligible core draws its next task from this
//     single queue.
//
// Global invariant (enforced by the engine): a selected task is removed
// from the shared queue before the next core is filled, so a task can
// never be dispatched to two cores at once.
//=============================================================================

using GlobalReadyQueue = PerCoreReadyQueue;

} // namespace ahs