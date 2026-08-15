#pragma once

#include <memory>
#include <string>
#include <vector>

#include "HybridSchedulerTypes.h"
#include "Scheduler.h"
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
     *   coreCount - Number of cores (affects multi-core policy preferences)
     *   cpuBoundRatio - Threshold for CPU-bound classification
     *   ioBoundRatio - Threshold for I/O-bound classification
     */
    explicit HybridScheduler(
        const Workload& workload,
        std::size_t coreCount = 1,
        double cpuBoundRatio = 2.0,
        double ioBoundRatio = 0.5);

    // Default constructor for testing (creates empty scheduler)
    HybridScheduler() = default;

    // Scheduler interface
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] const Task* selectNextTask(
        const std::vector<const Task*>& eligibleTasks) const override;

    // Hybrid-specific query methods
    [[nodiscard]] const HybridDecision& getDecision() const;
    [[nodiscard]] const WorkloadProfile& getProfile() const;
    [[nodiscard]] bool isValid() const;

private:
    mutable std::unique_ptr<Scheduler> selectedScheduler_;
    HybridDecision decision_;
    WorkloadProfile profile_;
    bool valid_ = false;
};

} // namespace ahs