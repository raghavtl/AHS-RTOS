#pragma once

#include <string>

namespace ahs {

// Existing scheduler policies the Phase-8 adaptive layer may recommend. Each
// value maps to one of the existing Scheduler implementations through
// ahs::makeScheduler (see AdaptiveScheduler.h); the adaptive layer never
// executes anything itself.
enum class RecommendedScheduler {
    FCFS,
    SJF,
    PRIORITY,
    ROUND_ROBIN,
    EDF,
    RATE_MONOTONIC,
    NONE,
};

struct SchedulingRecommendation {
    RecommendedScheduler scheduler = RecommendedScheduler::NONE;

    // True when the workload is deadline-sensitive and the recommended policy
    // was proven SCHEDULABLE by the Phase-7 analysis, or when the workload has
    // no deadlines at all (nothing to endanger). False when a
    // deadline-sensitive workload could not be proven schedulable; the reason
    // string then states why explicitly. The recommendation never claims
    // guaranteed deadline safety that the analysis did not prove.
    bool realTimeSafe = false;

    std::string reason;

    // Human-readable policy name (e.g. "EDF").
    [[nodiscard]] std::string schedulerName() const;

    // Key accepted by the existing CLI scheduler factory (e.g. "edf", "rr").
    [[nodiscard]] std::string schedulerKey() const;
};

} // namespace ahs
