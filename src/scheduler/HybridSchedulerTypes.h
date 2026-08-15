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
    NONE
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
    }
    return "unknown";
}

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

    // Multi-core context
    std::size_t coreCount = 1;

    [[nodiscard]] bool operator==(const WorkloadProfile&) const = default;
};

// Build a WorkloadProfile from a classified workload and analysis results.
WorkloadProfile buildWorkloadProfile(
    const WorkloadClassification& classification,
    const AnalysisResult& edfAnalysis,
    const AnalysisResult& rmAnalysis,
    const Workload& workload,
    std::size_t coreCount = 1);

// The hybrid decision function: given a profile, select a policy.
// Pure function - no side effects, fully deterministic.
HybridDecision makeHybridDecision(const WorkloadProfile& profile);

// Map a HybridPolicy to the corresponding existing Scheduler implementation.
[[nodiscard]] std::unique_ptr<Scheduler> makeHybridScheduler(HybridPolicy policy);

// Check if a HybridPolicy is a real-time policy (EDF or RM).
[[nodiscard]] inline bool isRealTimePolicy(HybridPolicy policy) {
    return policy == HybridPolicy::EDF || policy == HybridPolicy::RATE_MONOTONIC;
}

} // namespace ahs