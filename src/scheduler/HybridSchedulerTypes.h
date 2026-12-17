#pragma once

#include <memory>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "../classification/WorkloadClassification.h"
#include "../realtime/RealtimeTypes.h"
#include "../scheduler/Scheduler.h"
#include "../adaptive/SchedulingRecommendation.h"
#include "../workload/Workload.h"

namespace ahs {

// ---------------------------------------------------------------------------
// Phase 12: Hybrid Adaptive Scheduling Types
// ---------------------------------------------------------------------------

// Scheduling policies available for hybrid selection.
// Maps directly to existing Scheduler implementations.
enum class HybridPolicy {
    FCFS,
    SJF,
    PRIORITY,
    ROUND_ROBIN,
    EDF,
    RATE_MONOTONIC,
    NONE,
    PER_CORE
};

// Human-readable name for a HybridPolicy.
[[nodiscard]] inline const char* hybridPolicyName(HybridPolicy policy) {
    switch (policy) {
        case HybridPolicy::FCFS: return "FCFS";
        case HybridPolicy::SJF: return "SJF";
        case HybridPolicy::PRIORITY: return "Priority";
        case HybridPolicy::ROUND_ROBIN: return "Round Robin";
        case HybridPolicy::EDF: return "EDF";
        case HybridPolicy::RATE_MONOTONIC: return "RM";
        case HybridPolicy::NONE: return "None";
        case HybridPolicy::PER_CORE: return "Per-core policies";
    }
    return "Unknown";
}

// CLI key for a HybridPolicy (matches createScheduler in main.cpp).
[[nodiscard]] inline const char* hybridPolicyKey(HybridPolicy policy) {
    switch (policy) {
        case HybridPolicy::FCFS: return "fcfs";
        case HybridPolicy::SJF: return "sjf";
        case HybridPolicy::PRIORITY: return "priority";
        case HybridPolicy::ROUND_ROBIN: return "rr";
        case HybridPolicy::EDF: return "edf";
        case HybridPolicy::RATE_MONOTONIC: return "rm";
        case HybridPolicy::NONE: return "none";
        case HybridPolicy::PER_CORE: return "per-core";
    }
    return "unknown";
};

// A single factor that influenced the scheduling decision.
struct DecisionFactor {
    std::string name;
    std::string value;
    std::string description;

    [[nodiscard]] bool operator==(const DecisionFactor&) const = default;
};

// Complete explanation of a hybrid scheduling decision.
struct HybridDecision {
    HybridPolicy selectedPolicy = HybridPolicy::NONE;
    bool realTimeSafe = false;
    std::string reason;
    std::vector<DecisionFactor> factors;

    // Convert to the existing SchedulingRecommendation for compatibility.
    [[nodiscard]] SchedulingRecommendation toSchedulingRecommendation() const;

    [[nodiscard]] bool operator==(const HybridDecision&) const = default;
};

// Aggregated workload profile used by the hybrid decision layer.
// Computed once per workload and reused for all decisions.
// Phase 13 additions: per-core distribution and load-balancing metrics.
struct WorkloadProfile {
    std::size_t taskCount = 0;
    long long totalCpuExecution = 0;
    long long totalIoExecution = 0;
    std::optional<double> cpuIoRatio;
    ComputeMix computeMix = ComputeMix::NONE;

    // Real-time characteristics
    bool realTimePresent = false;
    bool periodicPresent = false;
    bool allPeriodicRealTime = false;
    double totalUtilization = 0.0;
    bool hasUtilization = false;

    // Deadline pressure metrics
    long long minAbsoluteDeadline = 0;
    long long maxAbsoluteDeadline = 0;
    double avgDeadlinePressure = 0.0;  // execution / deadline ratio

    // Arrival pattern
    long long earliestArrival = 0;
    long long latestArrival = 0;
    bool simultaneousArrivals = false;

    // Priority semantics
    bool hasExplicitPriorities = false;
    bool prioritiesDistinct = false;

    // Schedulability analysis results
    bool edfSchedulable = false;
    bool rmSchedulable = false;
    bool edfProven = false;   // status == SCHEDULABLE
    bool rmProven = false;    // status == SCHEDULABLE

    // Phase 13: multi-core context
    std::size_t coreCount = 1;

    // Per-core task distribution: how many tasks are primarily assigned to each core
    std::vector<std::size_t> perCoreTaskCount;

    // Per-core CPU execution totals
    std::vector<long long> perCoreCpuExecution;

    // Per-core I/O execution totals
    std::vector<long long> perCoreIoExecution;

    // Per-core policy assignment
    std::vector<HybridPolicy> perCorePolicy;

    // Load balance metric: 0.0 = perfectly balanced, 1.0 = completely unbalanced
    double loadBalance = 0.0;

    [[nodiscard]] bool operator==(const WorkloadProfile&) const = default;
};

// Build a WorkloadProfile from a classified workload and analysis results.
// coreCount specifies the number of simulated cores; per-core distribution
// is computed when coreCount > 1.
WorkloadProfile buildWorkloadProfile(
    const WorkloadClassification& classification,
    const AnalysisResult& edfAnalysis,
    const AnalysisResult& rmAnalysis,
    const Workload& workload,
    std::size_t coreCount = 1);

// The hybrid decision function: given a profile, select a policy.
// Pure function - no side effects, fully deterministic.
// Phase 13: also produces per-core policy assignment and load balance estimate.
HybridDecision makeHybridDecision(const WorkloadProfile& profile);

// Map a HybridPolicy to the corresponding existing Scheduler implementation.
[[nodiscard]] std::unique_ptr<Scheduler> makeHybridScheduler(HybridPolicy policy);

// Check if a HybridPolicy is a real-time policy (EDF or RM).
[[nodiscard]] inline bool isRealTimePolicy(HybridPolicy policy) {
    return policy == HybridPolicy::EDF || policy == HybridPolicy::RATE_MONOTONIC;
}

// Phase 13: explain the per-core policy assignment based on workload profile
[[nodiscard]] std::string explainCorePolicyAssignment(const WorkloadProfile& profile, std::size_t coreCount);

// Phase 13: produce a justification string for a given policy given profile
[[nodiscard]] std::string policyJustification(HybridPolicy policy, const WorkloadProfile& profile);

} // namespace ahs
