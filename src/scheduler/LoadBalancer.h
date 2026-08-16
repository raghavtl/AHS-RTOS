#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "PerCoreReadyQueue.h"
#include "../core/Task.h"

namespace ahs {

// ============================================================================
// Core Load Sample
// ============================================================================

// Instantaneous load of one simulated core, measured from the REAL execution
// state: the queued READY tasks' remaining CPU time. This is the quantity
// the Phase 15 balancer compares across cores.
struct CoreLoadSample {
    std::size_t coreId = 0;
    int pendingCpu = 0;   // sum of remaining CPU time of queued READY tasks
    int queuedTasks = 0;  // number of queued READY tasks
};

// ============================================================================
// Balancing Action
// ============================================================================

// A deterministic Phase 15 balancing/stealing decision. The ExecutionEngine
// executes the returned action against the real per-core ready queues; the
// LoadBalancer itself never mutates queues, so its decisions are pure,
// testable functions of the given execution snapshot.
struct BalancingAction {
    enum class Kind { NONE, MIGRATE, STEAL };

    Kind kind = Kind::NONE;
    std::size_t sourceCore = 0;  // core whose ready queue loses the task
    std::size_t destCore = 0;    // core whose ready queue gains the task
    int taskId = -1;             // READY task being moved
    std::string reason;          // human-readable explanation
};

// ============================================================================
// LoadBalancer
//
// Phase 15: adaptive multi-core load balancing + work stealing.
//
// The LoadBalancer is a pure decision component. It measures per-core load
// from the real per-core ready queues, detects meaningful imbalance, and
// deterministically selects:
//
//   - a migration: move a queued READY task from the most loaded core to the
//     least loaded core when the imbalance exceeds the threshold AND the
//     move does not overshoot the load difference (2 * remaining <=
//     difference, so equal-size moves that fully balance the cores are
//     allowed; overshooting moves are blocked to avoid ping-pong);
//   - a steal: an idle/free core takes a queued READY task from the most
//     loaded non-empty core when its own queue is empty.
//
// Determinism rules:
//   - most/least loaded core ties resolve to the LOWEST core ID
//   - candidate selection: smallest remaining CPU time in the current phase;
//     ties resolve to the smallest arrival time then the smallest task ID
//     (matching the queue's own ordering)
//
// The imbalance threshold follows the project convention (0.25, the same
// value used by MultiCoreScheduler::shouldStealFrom): a difference smaller
// than threshold * maxLoad is NOT meaningful and no action is taken.
// ============================================================================

class LoadBalancer {
public:
    // threshold must be in the open interval (0, 1).
    explicit LoadBalancer(double imbalanceThreshold = 0.25);

    [[nodiscard]] double imbalanceThreshold() const noexcept {
        return threshold_;
    }

    // True when max(min) per-core load difference exceeds
    // threshold * max load with at least two cores.
    [[nodiscard]] bool isImbalanced(
        const std::vector<CoreLoadSample>& samples) const;

    // Core with the highest pendingCpu; ties resolve to the lowest core ID.
    // Returns nullopt for an empty sample set.
    [[nodiscard]] std::optional<std::size_t> mostLoadedCore(
        const std::vector<CoreLoadSample>& samples) const;

    // Core with the lowest pendingCpu; ties resolve to the lowest core ID.
    // Returns nullopt for an empty sample set.
    [[nodiscard]] std::optional<std::size_t> leastLoadedCore(
        const std::vector<CoreLoadSample>& samples) const;

    // Deterministic migration/stealing candidate in a source queue:
    // the READY task with the smallest remaining CPU time in its current
    // phase; ties resolve to (arrival time, task ID).
    [[nodiscard]] const Task* selectCandidate(
        const PerCoreReadyQueue& sourceQueue) const;

    // Plan one migration for the current snapshot. Returns Kind::NONE when
    // the workload is balanced, no candidate exists, or the move would
    // overshoot the load difference (2 * remaining > difference), which
    // would reverse the imbalance and cause ping-pong oscillation.
    [[nodiscard]] BalancingAction planBalancing(
        const std::vector<CoreLoadSample>& samples,
        const std::vector<PerCoreReadyQueue>& queues) const;

    // Plan one work steal for an idle core whose own queue is empty.
    // The thief takes a READY task from the most loaded non-empty core.
    // Returns Kind::NONE when there is no valid stealing opportunity.
    [[nodiscard]] BalancingAction planSteal(
        std::size_t thiefCore,
        const std::vector<CoreLoadSample>& samples,
        const std::vector<PerCoreReadyQueue>& queues) const;

private:
    double threshold_;
};

} // namespace ahs