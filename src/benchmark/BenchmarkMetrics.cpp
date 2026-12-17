#include "BenchmarkMetrics.h"
#include "../application/SchedulerNames.h"
#include "../realtime/RealtimeTypes.h"
#include <cmath>

namespace ahs {
namespace benchmark {

BenchmarkMetrics extractMetrics(const ahs::app::ExperimentResult& result) {
    BenchmarkMetrics m;
    if (result.status != ahs::app::ExperimentResult::Status::SUCCESS) {
        m.executionSkipped = true;
        m.skipReason = "experiment not successful";
        return m;
    }
    if (!result.executed) {
        m.executionSkipped = true;
        m.skipReason = result.skipReason;
        return m;
    }
    m.totalTime = result.totalTime;
    m.busyTime = result.busyTime;
    m.idleTime = result.idleTime;
    m.capacityUtilization = result.capacityUtilization;
    m.allCompleted = result.allCompleted;
    m.completedCount = (int)result.completions.size();
    m.migrations = result.totalMigrations;
    m.steals = result.totalSteals;
    m.perCore = result.perCore;
    m.tasksPerCore = result.tasksPerCore;
    m.contextSwitchesPerCore = result.contextSwitchesPerCore;
    m.preemptionsPerCore = result.preemptionsPerCore;
    m.completions = result.completions;
    m.cpuDemand = result.cpuDemand;
    m.ioDemand = result.ioDemand;
    if (result.utilization.has_value()) m.workloadUtilization = *result.utilization;
    // Derive contextSwitch total from per-core sum
    int cs = 0, pr = 0;
    for (int v : m.contextSwitchesPerCore) cs += v;
    for (int v : m.preemptionsPerCore) pr += v;
    m.contextSwitches = cs;
    m.preemptions = pr;
    // Per-core migrations/steals: ExperimentResult does not store per-core breakdown, but we can infer from engineResult if available via rawResult->engineResult perCoreMigrations? For now keep total and distribute 0; check engineResult if present
    if (result.engineResult.has_value()) {
        auto& er = *result.engineResult;
        auto mig = er.migrationsPerCore();
        auto steals = er.stealsPerCore();
        m.migrationsPerCore.assign(mig.begin(), mig.end());
        m.stealsPerCore.assign(steals.begin(), steals.end());
        // Ensure size matches coreCount
        if (m.migrationsPerCore.size() != result.coreCount) m.migrationsPerCore.assign(result.coreCount, 0);
        if (m.stealsPerCore.size() != result.coreCount) m.stealsPerCore.assign(result.coreCount, 0);
        if (result.workloadSnapshot) {
            for (const auto& task : result.workloadSnapshot->tasks()) {
                const auto latency = er.taskLatency(task);
                if (!latency) continue;
                ++m.latencyCount;
                m.turnaroundSum += latency->turnaround;
                m.waitingSum += latency->readyWaiting;
                if (latency->response) {
                    ++m.responseCount;
                    m.responseSum += *latency->response;
                }
            }
        }
    } else {
        m.migrationsPerCore.assign(result.coreCount, 0);
        m.stealsPerCore.assign(result.coreCount, 0);
    }
    // Queue metrics
    m.queueMode = result.engineResult ? result.engineResult->queueMode() : "unknown";
    m.maxReady = result.globalQueueMaxLength;
    m.successfulEnqueues = result.globalQueueTotalEnqueues;
    // Deadlines
    if (result.analyses.deadlines.has_value()) {
        m.missedDeadlines = (int)result.analyses.deadlines->missedCount;
        m.allMet = result.analyses.deadlines->allDeadlinesMet;
        m.assessedDeadlines = static_cast<int>(result.analyses.deadlines->taskResults.size());
        m.metCount = m.assessedDeadlines - m.missedDeadlines;
    }
    // Analysis statuses and details (RECORDED where engine provides)
    auto statusName = [](ahs::SchedulabilityStatus s)->std::string {
        switch(s){
            case SchedulabilityStatus::SCHEDULABLE: return "SCHEDULABLE";
            case SchedulabilityStatus::NOT_SCHEDULABLE: return "NOT_SCHEDULABLE";
            case SchedulabilityStatus::NOT_PROVEN: return "NOT_PROVEN";
            case SchedulabilityStatus::INVALID_INPUT: return "INVALID_INPUT";
        }
        return "UNKNOWN";
    };
    m.edfStatus = statusName(result.analyses.edf.status);
    m.rmStatus = statusName(result.analyses.rm.status);
    m.edfUtilization = result.analyses.edf.utilization;
    m.rmUtilization = result.analyses.rm.utilization;
    m.edfBound = result.analyses.edf.bound;
    m.rmBound = result.analyses.rm.bound;
    m.edfReason = result.analyses.edf.reason.empty() ? "NOT_AVAILABLE" : result.analyses.edf.reason;
    m.rmReason = result.analyses.rm.reason.empty() ? "NOT_AVAILABLE" : result.analyses.rm.reason;
    if (result.analyses.gedf.has_value()) {
        m.gedfStatus = statusName(result.analyses.gedf->status);
        m.gedfUtilization = result.analyses.gedf->utilization;
        m.gedfBound = result.analyses.gedf->bound;
        m.gedfReason = result.analyses.gedf->reason.empty() ? "NOT_AVAILABLE" : result.analyses.gedf->reason;
    } else {
        m.gedfStatus = "NOT_AVAILABLE";
        m.gedfReason = "NOT_AVAILABLE";
    }
    if (result.analyses.feasibility.has_value()) {
        m.feasibility = *result.analyses.feasibility;
    } else {
        m.feasibility = "NOT_AVAILABLE";
    }
    return m;
}

void computeDerived(BenchmarkMetrics& m, int /*taskCount*/) {
    // DERIVED metrics only from authoritative values, clearly marked
    if (m.executionSkipped) return;
    if (m.totalTime > 0) {
        m.derivedThroughput = static_cast<double>(m.completedCount) / static_cast<double>(m.totalTime);
    } else {
        m.derivedThroughput = std::nullopt;
    }
    if (m.assessedDeadlines > 0) {
        m.derivedSuccessRate = static_cast<double>(m.metCount) / m.assessedDeadlines;
    } else {
        m.derivedSuccessRate = std::nullopt;
    }
    m.derivedAvgUtil = m.capacityUtilization;
    // Average completion time (DERIVED)
    if (!m.completions.empty()) {
        double sum=0; for (auto& kv: m.completions) sum+=kv.second;
        m.derivedAvgCompletion = sum / (double)m.completions.size();
    } else {
        m.derivedAvgCompletion = std::nullopt;
    }
}

} // namespace benchmark
} // namespace ahs
