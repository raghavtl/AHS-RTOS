#pragma once
#include "BenchmarkConfig.h"
#include "BenchmarkResult.h"
#include <string>
#include <vector>

namespace ahs {
namespace benchmark {

class BenchmarkRunner {
public:
    // Run full benchmark matrix; returns dataset; if error, returns empty dataset and sets error string
    static BenchmarkDataset run(const BenchmarkConfig& config, std::string& error);
    // Run single experiment via real engine
    static BenchmarkRunResult runOne(const BenchmarkConfig& config,
                                     const std::string& profile,
                                     const std::string& scheduler,
                                     int cores,
                                     int seed,
                                     int repetition,
                                     const std::string& benchmarkId);
    // Helpers to convert GeneratedTask to ExperimentRequest
    static bool validateConfig(const BenchmarkConfig& cfg, std::string& error);
};

} // namespace benchmark
} // namespace ahs
