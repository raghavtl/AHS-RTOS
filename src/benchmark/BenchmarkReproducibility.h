#pragma once
#include "BenchmarkResult.h"
#include "BenchmarkConfig.h"
#include <string>

namespace ahs {
namespace api { class JsonValue; }
namespace benchmark {

struct ReproducibilityReport {
    bool passed = false;
    std::string workloadIdentical; // PASS/FAIL
    std::string engineDeterministic; // PASS/FAIL
    std::string overall; // PASS/FAIL
    std::string details;
    std::string workloadHash1;
    std::string workloadHash2;
    std::string metricsHash1;
    std::string metricsHash2;
};

class BenchmarkReproducibility {
public:
    // Verify that same config+seed produces same workload and equivalent engine result
    static ReproducibilityReport verify(const BenchmarkConfig& config,
                                        const std::string& profile,
                                        const std::string& scheduler,
                                        int cores,
                                        int seed);
    static std::string metricsFingerprint(const BenchmarkRunResult& run);
    static ReproducibilityReport replaySaved(const api::JsonValue& cell);
};

} // namespace benchmark
} // namespace ahs
