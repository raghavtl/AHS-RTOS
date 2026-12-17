#pragma once
#include <string>
#include <vector>
#include <map>
#include <optional>
#include "../application/ExperimentResult.h"
#include "../execution/ExecutionResult.h"
#include "BenchmarkConfig.h"

namespace ahs {
namespace benchmark {

struct BenchmarkExperimentSpec {
    std::string benchmarkId;
    std::string workloadId;
    std::string workloadHash;
    std::string profile; // e.g., cpu-bound
    std::string scheduler; // e.g., edf
    std::string schedulerDisplay; // e.g., EDF
    int cores = 1;
    int seed = 42;
    int repetition = 0;
    int taskCount = 0;
    std::string workloadText; // file content
};

struct BenchmarkMetrics {
    // Authoritative engine metrics - Execution (RECORDED)
    int totalTime = 0; // RECORDED
    int busyTime = 0; // RECORDED
    int idleTime = 0; // RECORDED
    double capacityUtilization = 0.0; // RECORDED
    bool allCompleted = false; // RECORDED
    int completedCount = 0; // RECORDED
    int missedDeadlines = 0; // RECORDED
    int metCount = 0; // RECORDED
    int assessedDeadlines = 0;
    long long turnaroundSum = 0;
    long long waitingSum = 0;
    long long responseSum = 0;
    int latencyCount = 0;
    int responseCount = 0;
    bool allMet = false; // RECORDED
    int contextSwitches = 0; // RECORDED
    int preemptions = 0; // RECORDED
    int migrations = 0; // RECORDED
    int steals = 0; // RECORDED
    std::string queueMode; // RECORDED
    int maxReady = 0; // RECORDED
    int successfulEnqueues = 0; // RECORDED
    std::vector<int> tasksPerCore; // RECORDED
    std::vector<int> contextSwitchesPerCore; // RECORDED
    std::vector<int> preemptionsPerCore; // RECORDED
    std::vector<int> migrationsPerCore; // RECORDED
    std::vector<int> stealsPerCore; // RECORDED
    std::vector<ahs::CoreExecutionMetrics> perCore; // RECORDED
    std::map<int,int> completions; // RECORDED task -> completion time
    // Workload INPUT metrics
    long long cpuDemand = 0; // INPUT
    long long ioDemand = 0; // INPUT
    std::optional<double> workloadUtilization; // INPUT actual U, NOT_AVAILABLE if not periodic
    // Analysis/feasibility where available (RECORDED where engine provides, else NOT_AVAILABLE)
    std::string edfStatus = "NOT_AVAILABLE";
    std::string rmStatus = "NOT_AVAILABLE";
    std::string gedfStatus = "NOT_AVAILABLE";
    std::string edfReason = "NOT_AVAILABLE";
    std::string rmReason = "NOT_AVAILABLE";
    std::string gedfReason = "NOT_AVAILABLE";
    double edfUtilization = 0.0;
    double rmUtilization = 0.0;
    double gedfUtilization = 0.0;
    double edfBound = 0.0;
    double rmBound = 0.0;
    double gedfBound = 0.0;
    std::string feasibility = "NOT_AVAILABLE";
    bool executionSkipped = false;
    std::string skipReason;
    // Derived metrics (marked DERIVED) - computed from RECORDED
    std::optional<double> derivedThroughput; // DERIVED: completed/totalTime
    std::optional<double> derivedSuccessRate; // DERIVED: met/assessed deadlines
    std::optional<double> derivedAvgUtil; // DERIVED: busy/(total*cores)
    std::optional<double> derivedAvgCompletion; // DERIVED: avg completion time
    // Missing handling: values above default to NOT_AVAILABLE where applicable
};

struct BenchmarkRunResult {
    BenchmarkExperimentSpec spec;
    BenchmarkMetrics metrics;
    bool valid = false;
    std::vector<std::string> issues; // validation issues
    bool stale = false; // stale/mismatched protection
    std::string configHash; // for stale detection
    // Reproducibility metadata
    std::string softwareVersion = "1.0.0"; // AHS-RTOS version
    std::string benchmarkToolVersion = "22";
    std::string timestamp;
    // Raw authoritative result (for export)
    std::optional<ahs::app::ExperimentResult> rawResult;
    // For comparison
    double normalizedScore = 0.0; // lower better
    bool evaluable = false;
};

struct BenchmarkDataset {
    std::string benchmarkId;
    BenchmarkConfig config;
    std::vector<BenchmarkRunResult> runs;
    std::string generatedAt;
    std::string softwareVersion = "1.0.0";
};

// Forward declare to avoid circular
struct BenchmarkSummaryEntry {
    std::string profile;
    std::string scheduler;
    int cores = 0;
    int runs = 0;
    int validRuns = 0;
    double meanTotalTime = 0;
    double meanMissed = 0;
    double meanUtilization = 0;
    double meanMigrations = 0;
    double meanSteals = 0;
    double meanContextSwitches = 0;
    double successRate = 0; // fraction all_met
};

} // namespace benchmark
} // namespace ahs
