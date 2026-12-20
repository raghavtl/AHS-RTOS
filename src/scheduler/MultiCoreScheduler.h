#pragma once

#include <memory>
#include <vector>
#include <map>
#include <string>
#include <functional>

#include "Scheduler.h"
#include "HybridSchedulerTypes.h"

namespace ahs {

// ============================================================================
// Core Load Information
// ============================================================================

// Per-core execution accounting, parallel to CoreExecutionMetrics in
// ExecutionResult but maintained by the MultiCoreScheduler for decision-making.
struct CoreLoadInfo {
    std::size_t coreId = 0;
    int busyTime = 0;
    int idleTime = 0;
    double utilization = 0.0;
    int readyTaskCount = 0;
    int runningTaskCount = 0;

    [[nodiscard]] double overallUtilization() const;
};

// ============================================================================
// MultiCoreScheduler
//
// A meta-scheduler that manages per-core scheduling for multi-core execution.
// It divides the READY task set across configured cores, assigning each core
// a potentially different scheduler policy based on the workload characteristics
// of tasks dispatched to that core.
//
// Responsibility:
//   - Decides WHERE simulated work executes (which core(s))
//   - Decides WHICH policy/configuration is appropriate per core
//   - Supports load balancing across cores
//   - Supports work stealing between cores
//
// The MultiCoreScheduler is NOT a new scheduling algorithm - it is a
// core-orchestrator that delegates to existing Scheduler implementations
// on a per-core basis. This preserves the single-responsibility principle:
//
//   MultiCoreScheduler: decides core assignment and per-core policy
//   Per-Core Scheduler: decides which task runs on that core
//   ExecutionEngine: executes the chosen task
//
// The per-core policy selection is made once at construction time (per-workload)
// and cached, ensuring deterministic behavior across all dispatch calls.
//
class MultiCoreScheduler : public Scheduler {
public:
    /*
     * Construct a MultiCoreScheduler for the given workload and core count.
     *
     * The workload is analyzed and tasks are distributed across cores based on
     * their characteristics (CPU/IO mix, deadlines, periods, priorities).
     * Each core receives a policy best suited to its assigned task subset.
     *
     * Parameters:
     *   workload - The workload to schedule
     *   coreCount - Number of simulated cores (1 implies single-core mode)
     *   policyMap - Optional callable(core_id) -> HybridPolicy for custom
     *               per-core policy assignment. If not provided, a default
                 distribution based on workload characteristics is used.
     *   cpuBoundRatio - Threshold for CPU-bound classification (default 2.0)
     *   ioBoundRatio - Threshold for I/O-bound classification (default 0.5)
     *
     * Throws std::invalid_argument if coreCount is 0.
     */
    MultiCoreScheduler(
        const Workload& workload,
        std::size_t coreCount,
        std::function<HybridPolicy(std::size_t)> policyMap = {},
        double cpuBoundRatio = 2.0,
        double ioBoundRatio = 0.5);

    // Default constructor for testing (single-core, FCFS mode)
    MultiCoreScheduler() = default;

    // Scheduler interface
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] const Task* selectNextTask(
        const std::vector<const Task*>& eligibleTasks) const override;
    [[nodiscard]] const Task* selectNextTaskForCore(
        const std::vector<const Task*>& eligibleTasks,
        std::size_t coreId) const override;

    int getQuantum() const override;
    int quantumForCore(std::size_t core) const override;
    std::string policyNameForCore(std::size_t core) const override;
    std::optional<long long> preemptionRank(const Task& task, std::size_t core) const override;
    bool sharedPreemptionOrder() const override;
    void reset() const override;
    void onTaskReady(const Task* task) const override;

    // Multi-core-specific query methods
    [[nodiscard]] const HybridDecision& getDecision() const;
    [[nodiscard]] const WorkloadProfile& getProfile() const;
    [[nodiscard]] const std::vector<CoreLoadInfo>& getCoreLoads() const;
    [[nodiscard]] bool isValid() const;

    // Query which policy is assigned to which core
    [[nodiscard]] HybridPolicy getCorePolicy(std::size_t coreId) const;
    [[nodiscard]] const std::map<std::size_t, HybridPolicy>& getCorePolicyMap() const;

private:
    mutable std::unique_ptr<Scheduler> selectedScheduler_;
    std::vector<std::unique_ptr<Scheduler>> perCoreSchedulers_;
    HybridDecision decision_;
    WorkloadProfile profile_;
    std::vector<CoreLoadInfo> coreLoads_;
    std::map<std::size_t, HybridPolicy> corePolicyMap_;
    bool valid_ = false;
};

// Default policy map: distribute policies across cores based on workload
// characteristics. Returns a policy appropriate for the core's task subset.
[[nodiscard]] HybridPolicy defaultPolicyMap(std::size_t coreId, std::size_t coreCount,
                                              const WorkloadProfile& profile);

// Simple work-stealing hint: returns true when the core should attempt
// to steal tasks from neighboring cores. The default threshold is based
// on utilization difference.
[[nodiscard]] bool shouldStealFrom(std::size_t fromCore, std::size_t toCore,
                                    const std::vector<CoreLoadInfo>& coreLoads);

// ----------------------------------------------------------------------------
// Factory: create a MultiCoreScheduler for the given workload and core count.
// The returned Scheduler is a unique_ptr managing the MultiCoreScheduler.
// ----------------------------------------------------------------------------
std::unique_ptr<Scheduler> makeMultiCoreScheduler(
    const Workload& workload,
    std::size_t coreCount);

// ----------------------------------------------------------------------------
// Factory with custom policy map.
// ----------------------------------------------------------------------------
std::unique_ptr<Scheduler> makeMultiCoreScheduler(
    const Workload& workload,
    std::size_t coreCount,
    std::function<HybridPolicy(std::size_t)> policyMap);

// ----------------------------------------------------------------------------
// Factory with all parameters.
// ----------------------------------------------------------------------------
std::unique_ptr<Scheduler> makeMultiCoreScheduler(
    const Workload& workload,
    std::size_t coreCount,
    std::function<HybridPolicy(std::size_t)> policyMap,
    double cpuBoundRatio,
    double ioBoundRatio);

} // namespace ahs