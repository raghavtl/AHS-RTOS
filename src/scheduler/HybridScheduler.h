#pragma once

#include <memory>
#include <string>
#include <vector>

#include "HybridSchedulerTypes.h"
#include "Scheduler.h"
#include "EDFScheduler.h"
#include "RoundRobinScheduler.h"
#include "SJFScheduler.h"
#include "../core/Task.h"
#include "../classification/WorkloadClassifier.h"
#include "../realtime/SchedulabilityAnalyzer.h"
#include "../workload/Workload.h"

namespace ahs {

/*
 * HybridScheduler
 *
 * A meta-scheduler that uses the hybrid adaptive decision logic to select
 * an appropriate underlying scheduler for the workload, then delegates all
 * scheduling decisions to that selected scheduler.
 *
 * The hybrid scheduler is NOT a new scheduling algorithm - it is a policy
 * selector that reuses existing Scheduler implementations. This preserves
 * the single-responsibility principle:
 *
 *   HybridScheduler: decides WHICH policy to use
 *   Selected Scheduler: decides WHICH task runs
 *   ExecutionEngine: executes the chosen task
 *
 * The decision is made once at construction time (per-workload) and cached,
 * ensuring deterministic behavior across all dispatch calls.
 *
 * Phase 13 extensions:
 *   - Supports multi-core execution with per-core policy assignment
 *   - Load balancing awareness across cores
 *   - Work stealing infrastructure
 *   - Per-core metrics collection
 */

class HybridScheduler : public Scheduler {
public:
    /*
     * Construct a HybridScheduler for the given workload.
     *
     * The workload is analyzed and a scheduling policy is selected.
     * The decision is cached and used for all subsequent selectNextTask calls.
     *
     * Parameters:
     *   workload - The workload to schedule
     *   coreCount - Number of cores (1 = single-core, >1 = multi-core mode)
     *   cpuBoundRatio - Threshold for CPU-bound classification
     *   ioBoundRatio - Threshold for I/O-bound classification
     *
     * When coreCount > 1, the scheduler enters multi-core mode where
     * tasks are distributed across cores with per-core policy assignment.
     * When coreCount == 1, behavior is identical to the original single-core mode.
     */
    explicit HybridScheduler(
        const Workload& workload,
        std::size_t coreCount = 1,
        double cpuBoundRatio = 2.0,
        double ioBoundRatio = 0.5,
        bool runtimeAdaptive = false);

    // Default constructor for testing (creates empty scheduler)
    HybridScheduler() = default;

    // Scheduler interface
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] const Task* selectNextTask(
        const std::vector<const Task*>& eligibleTasks) const override;
    [[nodiscard]] const Task* selectNextTaskForCore(
        const std::vector<const Task*>& eligibleTasks,
        std::size_t coreId) const override;

    int getQuantum() const override;
    int quantumForCore(std::size_t core) const override;
    int dispatchQuantum(std::size_t core, const std::vector<const Task*>& eligible) const override;
    std::string activeDispatchPolicy(std::size_t core) const override;
    std::string policyNameForCore(std::size_t core) const override;
    std::optional<long long> preemptionRank(const Task& task, std::size_t core) const override;
    bool sharedPreemptionOrder() const override;
    void reset() const override;
    void onTaskReady(const Task* task) const override;

    // Hybrid-specific query methods
    [[nodiscard]] const HybridDecision& getDecision() const;
    [[nodiscard]] const WorkloadProfile& getProfile() const;
    [[nodiscard]] bool isValid() const;

    // Phase 13: multi-core query methods (delegated to MultiCoreScheduler when applicable)
    [[nodiscard]] std::size_t effectiveCoreCount() const;

private:
    mutable std::unique_ptr<Scheduler> selectedScheduler_;
    HybridDecision decision_;
    WorkloadProfile profile_;
    bool valid_ = false;
    bool runtimeAdaptive_ = false;
    EDFScheduler runtimeEdf_;
    SJFScheduler runtimeSjf_;
    RoundRobinScheduler runtimeRr_{0, true};
    mutable std::vector<const Scheduler*> dispatchPolicies_;
};

// ============================================================================
// Factory: create a HybridScheduler for the given workload and core count.
// ============================================================================

std::unique_ptr<Scheduler> makeHybridScheduler(
    const Workload& workload,
    std::size_t coreCount = 1);

} // namespace ahs