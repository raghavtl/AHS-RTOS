#pragma once

#include <cstddef>
#include <vector>
#include <string>
#include <iostream>

// Include the types needed for the MultiCoreMetrics class
#include "HybridSchedulerTypes.h"

namespace ahs {

// ============================================================================
// Per-Core Execution Metrics
// ============================================================================

// Parallel to CoreExecutionMetrics in ExecutionResult but maintained
// by the MultiCoreScheduler for decision support and explainability.
struct PerCoreMetrics {
    std::size_t coreId = 0;
    int busyTime = 0;
    int idleTime = 0;
    double utilization = 0.0;     // busyTime / (busyTime + idleTime), 0 if total=0
    int taskCount = 0;            // number of tasks primarily assigned to this core
    int quantumExpirations = 0;   // count of quantum preemptions
    int contextSwitches = 0;      // count of context switches
    // Phase 15: tasks received by this core via real migration / work
    // stealing (populated from the ExecutionResult's actual queue moves).
    int migrations = 0;
    int steals = 0;

    [[nodiscard]] double overallUtilization() const;
    [[nodiscard]] std::string summary() const;
};

// ============================================================================
// MultiCore Metrics Aggregation
// ============================================================================

// Aggregate per-core metrics from a simulation run.
class MultiCoreMetrics {
public:
    // Default constructor: empty metrics
    MultiCoreMetrics();

    // Construct from per-core metrics vectors
    MultiCoreMetrics(std::vector<PerCoreMetrics> perCore,
                     int totalBusyTime = 0,
                     int totalIdleTime = 0,
                     int totalTaskCount = 0);

    // Copy constructor and assignment are defaulted
    MultiCoreMetrics(const MultiCoreMetrics&) = default;
    MultiCoreMetrics(MultiCoreMetrics&&) = default;
    MultiCoreMetrics& operator=(const MultiCoreMetrics&) = default;
    MultiCoreMetrics& operator=(MultiCoreMetrics&&) = default;

    // Add per-core metrics from a core
    void addCore(const PerCoreMetrics& metric);

    // Set total accounting
    void setTotalBusyTime(int time) { totalBusyTime_ = time; }
    void setTotalIdleTime(int time) { totalIdleTime_ = time; }
    void setTotalTaskCount(int count) { totalTaskCount_ = count; }

    // Accessors
    [[nodiscard]] const std::vector<PerCoreMetrics>& perCore() const { return perCore_; }
    [[nodiscard]] std::size_t coreCount() const { return perCore_.size(); }
    [[nodiscard]] int totalBusyTime() const { return totalBusyTime_; }
    [[nodiscard]] int totalIdleTime() const { return totalIdleTime_; }
    [[nodiscard]] int totalTaskCount() const { return totalTaskCount_; }
    [[nodiscard]] double overallUtilization() const;

    // Derived metrics
    [[nodiscard]] double averageUtilization() const;
    [[nodiscard]] double loadImbalance() const;
    [[nodiscard]] bool allCoresBalanced(double threshold = 0.15) const;

    // Output / reporting
    [[nodiscard]] std::string summary() const;
    [[nodiscard]] std::string perCoreSummary() const;

private:
    std::vector<PerCoreMetrics> perCore_;
    int totalBusyTime_ = 0;
    int totalIdleTime_ = 0;
    int totalTaskCount_ = 0;
};

// ============================================================================
// Free functions for metrics output
// ============================================================================

// Print multi-core metrics summary to stdout
void printMultiCoreMetricsSummary(const MultiCoreMetrics& metrics);

// Print per-core metrics detail to stdout
void printPerCoreMetricsDetail(const MultiCoreMetrics& metrics);

} // namespace ahs