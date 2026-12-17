#include "BenchmarkValidator.h"
#include "WorkloadGenerator.h"
#include <sstream>
#include <cmath>
#include <set>

namespace ahs {
namespace benchmark {

std::vector<std::string> BenchmarkValidator::validate(const BenchmarkRunResult& run) {
    std::vector<std::string> issues;
    const auto& m = run.metrics;
    const auto& spec = run.spec;
    if (run.stale) {
        issues.push_back("stale result: workload hash mismatch");
    }
    if (m.executionSkipped) {
        if (m.skipReason.empty()) issues.push_back("skipped execution has no reason");
        return issues;
    }
    if (m.totalTime <= 0) issues.push_back("totalTime is not positive");
    if (m.busyTime <0 || m.idleTime <0) issues.push_back("negative busy/idle");
    if (spec.cores <1) issues.push_back("invalid core count");
    if (m.perCore.size() != (size_t)spec.cores) {
        issues.push_back("per_core size "+std::to_string(m.perCore.size())+" != coreCount "+std::to_string(spec.cores));
    }
    // per-core busy+idle == totalTime
    for (size_t i=0;i<m.perCore.size();++i) {
        auto& pc = m.perCore[i];
        if (static_cast<long long>(pc.busyTime) + pc.idleTime != m.totalTime) {
            issues.push_back("core "+std::to_string(i)+" busy+idle != totalTime");
        }
        double expectedUtil = m.totalTime>0 ? (double)pc.busyTime/(double)m.totalTime : 0.0;
        if (std::fabs(pc.utilization - expectedUtil) > 1e-5) {
            issues.push_back("core "+std::to_string(i)+" utilization mismatch");
        }
        if (pc.busyTime<0 || pc.idleTime<0) issues.push_back("core "+std::to_string(i)+" negative busy/idle");
    }
    long long busySum = 0, idleSum = 0;
    for (const auto& core : m.perCore) {
        busySum += core.busyTime;
        idleSum += core.idleTime;
    }
    if (busySum != m.busyTime) issues.push_back("sum per-core busy != busyTime");
    if (idleSum != m.idleTime) issues.push_back("sum per-core idle != idleTime");
    if (m.totalTime > 0 && spec.cores > 0 &&
        std::fabs(m.capacityUtilization - m.busyTime / (static_cast<double>(m.totalTime) * spec.cores)) > 1e-9)
        issues.push_back("capacity utilization disagrees with busy, elapsed, and core count");
    if (m.capacityUtilization < -1e-9 || m.capacityUtilization > 1.0+1e-9) issues.push_back("capacityUtilization out of [0,1]");
    if (m.completedCount <0 || m.completedCount > spec.taskCount) issues.push_back("completedCount out of range");
    if (m.missedDeadlines <0 || m.missedDeadlines > spec.taskCount) issues.push_back("missedDeadlines out of range");
    if (m.migrations <0 || m.steals <0) issues.push_back("negative migrations/steals");
    if (m.contextSwitches <0 || m.preemptions <0) issues.push_back("negative contextSwitches/preemptions");
    if (m.maxReady <0 || m.successfulEnqueues <0) issues.push_back("negative queue stats");
    // Check derived metrics are from authoritative values only (we already ensure)
    return issues;
}

std::vector<std::string> BenchmarkValidator::validateDataset(const BenchmarkDataset& dataset) {
    std::vector<std::string> issues;
    if (dataset.runs.empty()) issues.push_back("dataset has no runs");
    // Check duplicates? Each spec should be unique
    std::set<std::string> keys;
    for (auto& r: dataset.runs) {
        std::string key = r.spec.profile+"|"+r.spec.scheduler+"|"+std::to_string(r.spec.cores)+"|"+std::to_string(r.spec.seed)+"|"+std::to_string(r.spec.repetition);
        if (!keys.insert(key).second) issues.push_back("duplicate run key: "+key);
        auto runIssues = validate(r);
        for (auto& iss: runIssues) issues.push_back(key+": "+iss);
    }
    return issues;
}

bool BenchmarkValidator::isStale(const BenchmarkRunResult& run, const std::string& regeneratedHash) {
    return run.spec.workloadHash != regeneratedHash;
}

std::string BenchmarkValidator::configHash(const BenchmarkConfig& config) {
    // FNV-1a of canonical string
    std::string s = config.canonicalString();
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c: s) { h ^= c; h *= 1099511628211ULL; }
    std::ostringstream oss;
    oss << std::hex << h;
    return oss.str();
}

} // namespace benchmark
} // namespace ahs
