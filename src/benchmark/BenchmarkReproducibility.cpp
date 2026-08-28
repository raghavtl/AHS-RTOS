#include "BenchmarkReproducibility.h"
#include "WorkloadGenerator.h"
#include "BenchmarkRunner.h"
#include <sstream>

namespace ahs {
namespace benchmark {

std::string BenchmarkReproducibility::metricsFingerprint(const BenchmarkRunResult& run) {
    std::ostringstream oss;
    oss << run.metrics.totalTime << "|"
        << run.metrics.busyTime << "|"
        << run.metrics.idleTime << "|"
        << run.metrics.capacityUtilization << "|"
        << run.metrics.completedCount << "|"
        << run.metrics.missedDeadlines << "|"
        << run.metrics.contextSwitches << "|"
        << run.metrics.migrations << "|"
        << run.metrics.steals << "|"
        << run.metrics.maxReady;
    // simple hash
    std::string s = oss.str();
    uint64_t h=1469598103934665603ULL;
    for (unsigned char c: s){ h ^= c; h *=1099511628211ULL; }
    std::ostringstream hex; hex<<std::hex<<h;
    return hex.str();
}

ReproducibilityReport BenchmarkReproducibility::verify(const BenchmarkConfig& config,
                                                       const std::string& profile,
                                                       const std::string& scheduler,
                                                       int cores,
                                                       int seed) {
    ReproducibilityReport rep;
    // Generate twice
    auto cfg = config;
    // Use runner to produce two runs with same seed
    std::string benchId = "REPRO-TEST";
    auto run1 = BenchmarkRunner::runOne(cfg, profile, scheduler, cores, seed, 0, benchId);
    auto run2 = BenchmarkRunner::runOne(cfg, profile, scheduler, cores, seed, 0, benchId);
    rep.workloadHash1 = run1.spec.workloadHash;
    rep.workloadHash2 = run2.spec.workloadHash;
    rep.metricsHash1 = metricsFingerprint(run1);
    rep.metricsHash2 = metricsFingerprint(run2);
    bool workloadSame = (run1.spec.workloadText == run2.spec.workloadText) && (run1.spec.workloadHash == run2.spec.workloadHash);
    bool metricsSame = (rep.metricsHash1 == rep.metricsHash2) && (run1.metrics.totalTime == run2.metrics.totalTime) && (run1.metrics.busyTime == run2.metrics.busyTime);
    rep.workloadIdentical = workloadSame ? "PASS" : "FAIL";
    rep.engineDeterministic = metricsSame ? "PASS" : "FAIL";
    rep.passed = workloadSame && metricsSame;
    rep.overall = rep.passed ? "PASS" : "FAIL";
    std::ostringstream details;
    details << "workload hash " << rep.workloadHash1 << " vs " << rep.workloadHash2 << "; metrics " << rep.metricsHash1 << " vs " << rep.metricsHash2;
    if (!run1.valid) details << " run1 issues: ";
    for (auto& iss: run1.issues) details << iss << ";";
    rep.details = details.str();
    return rep;
}

} // namespace benchmark
} // namespace ahs
