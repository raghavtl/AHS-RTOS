#pragma once
#include <string>
#include <vector>
#include <map>

namespace ahs {
namespace benchmark {

struct BenchmarkConfig {
    std::string benchmarkId;
    std::vector<std::string> profiles; // workload profiles to sweep
    std::vector<std::string> schedulers;
    std::vector<int> cores;
    std::vector<int> seeds;
    int repetitions = 1;
    int taskCount = 5;
    double utilizationTarget = -1.0; // -1 means use profile default
    std::string outputDir = "benchmark_results";
    int baseSeed = 42;
    std::map<std::string,std::string> extra;

    // Validation
    bool validate(std::string& error) const;
    std::string effectiveBenchmarkId() const;
    std::string canonicalString() const;
    // Derived helpers
    std::vector<std::string> effectiveProfiles() const;
    std::vector<std::string> effectiveSchedulers() const;
    std::vector<int> effectiveCores() const;
    std::vector<int> effectiveSeeds() const;
    int totalRuns() const; // profiles * schedulers * cores * seeds * reps
    static BenchmarkConfig defaultConfig();
};

// Default scheduler sets
std::vector<std::string> defaultSchedulers();
std::vector<int> defaultCores();
std::vector<std::string> defaultProfiles();

} // namespace benchmark
} // namespace ahs
