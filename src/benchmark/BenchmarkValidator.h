#pragma once
#include "BenchmarkResult.h"
#include <string>
#include <vector>

namespace ahs {
namespace benchmark {

class BenchmarkValidator {
public:
    // Validate single run result; returns issues (empty means valid)
    static std::vector<std::string> validate(const BenchmarkRunResult& run);
    // Validate entire dataset
    static std::vector<std::string> validateDataset(const BenchmarkDataset& dataset);
    // Stale/mismatched protection: check workload hash matches regenerated
    static bool isStale(const BenchmarkRunResult& run, const std::string& regeneratedHash);
    // Compute config hash for stale detection
    static std::string configHash(const BenchmarkConfig& config);
};

} // namespace benchmark
} // namespace ahs
