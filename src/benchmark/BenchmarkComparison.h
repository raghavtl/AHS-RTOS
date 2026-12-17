#pragma once
#include "BenchmarkResult.h"
#include <string>
#include <vector>
#include <map>

namespace ahs {
namespace benchmark {

struct ComparisonRow {
    std::string scheduler;
    std::string display;
    int cores = 0;
    std::string profile;
    int runs = 0;
    double meanTotalTime = 0;
    double meanUtilization = 0;
    double meanMissed = 0;
    double meanMigrations = 0;
    double meanSteals = 0;
    double meanContextSwitches = 0;
    std::optional<double> meanSuccessRate;
    int assessedRuns = 0;
    double score = 0; // normalized lower better
    std::string suitability; // BEST, SUITABLE, UNSUITABLE, N/A
    // Raw preserved
    double rawTotalTime = 0;
    double rawMissed = 0;
};

class BenchmarkComparison {
public:
    // Deterministic comparison across schedulers (same profile/cores)
    static std::vector<ComparisonRow> compareByScheduler(const std::vector<BenchmarkRunResult>& runs);
    // Across cores for same scheduler/profile
    static std::vector<ComparisonRow> compareByCores(const std::vector<BenchmarkRunResult>& runs);
    // Score calculation (same weighted scoring as dashboard: deadline 40, time 25, migr 10, steal 10, switch 5, util 10)
    static double scoreRow(const ComparisonRow& row, const std::vector<ComparisonRow>& all);
    static std::string suitabilityOf(const ComparisonRow& row, double bestScore, double bestMiss);
};

} // namespace benchmark
} // namespace ahs
