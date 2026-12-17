#include "BenchmarkComparison.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <map>
#include <set>
#include <tuple>

namespace ahs {
namespace benchmark {

namespace {

template<class GroupKey, class GroupOf, class CounterpartOf>
std::map<GroupKey, std::vector<const BenchmarkRunResult*>> matchedGroups(
    const std::vector<BenchmarkRunResult>& runs, GroupOf groupOf, CounterpartOf counterpartOf) {
    using Cell = decltype(counterpartOf(std::declval<const BenchmarkExperimentSpec&>()));
    std::set<GroupKey> groups;
    std::map<Cell, std::map<GroupKey, const BenchmarkRunResult*>> cells;
    for (const auto& run : runs) {
        const auto group = groupOf(run.spec);
        groups.insert(group);
        if (!run.valid || run.stale || run.metrics.executionSkipped || !run.metrics.allCompleted) continue;
        auto& entries = cells[counterpartOf(run.spec)];
        const auto [position, inserted] = entries.emplace(group, &run);
        if (!inserted) position->second = nullptr; // A duplicate cell is ambiguous.
    }
    std::map<GroupKey, std::vector<const BenchmarkRunResult*>> matched;
    for (const auto& [cell, entries] : cells) {
        if (entries.size() != groups.size() || std::any_of(entries.begin(), entries.end(),
            [](const auto& entry) { return entry.second == nullptr; })) continue;
        for (const auto& [group, run] : entries) matched[group].push_back(run);
    }
    return matched;
}

} // namespace

double BenchmarkComparison::scoreRow(const ComparisonRow& row, const std::vector<ComparisonRow>& all) {
    auto maxVal = [&](auto getter)->double {
        double m=0;
        for (auto& r: all) m = std::max(m, getter(r));
        return m>0?m:1.0;
    };
    double missesMax = maxVal([](const ComparisonRow& r){ return r.meanMissed; });
    double timeMax = maxVal([](const ComparisonRow& r){ return r.meanTotalTime; });
    double migrMax = maxVal([](const ComparisonRow& r){ return r.meanMigrations; });
    double stealMax = maxVal([](const ComparisonRow& r){ return r.meanSteals; });
    double switchMax = maxVal([](const ComparisonRow& r){ return r.meanContextSwitches; });
    double utilMax = maxVal([](const ComparisonRow& r){ return r.meanUtilization; });
    if (utilMax<=0) utilMax=1.0;
    double score = 40.0 * row.meanMissed / missesMax
                 + 25.0 * row.meanTotalTime / timeMax
                 + 10.0 * row.meanMigrations / migrMax
                 + 10.0 * row.meanSteals / stealMax
                 + 5.0 * row.meanContextSwitches / switchMax
                 + 10.0 * (1.0 - row.meanUtilization / utilMax);
    return score;
}

std::string BenchmarkComparison::suitabilityOf(const ComparisonRow& row, double bestScore, double bestMiss) {
    // Deterministic, workload-specific suitability.
    // Order: valid -> successful -> real-time feasibility -> deadline -> suitability -> winner
    // BEST within 2% tolerance of bestScore, but only if deadline requirement met (miss==0) and real-time feasible.
    double tol = std::max(0.02 * bestScore, 0.0001);
    // Real-time safety gate: if row has any feasibility failure (analysis indicates NOT_SCHEDULABLE) it cannot be BEST
    // For this C++ layer, we use miss==0 as deadline gate; feasibility gate is applied in caller where analysis status is known.
    // Here we treat miss==0 as deadline gate.
    if (row.meanMissed==0 && row.score <= bestScore + tol) return "BEST";
    if (row.meanMissed==0) return "SUITABLE";
    if (row.meanMissed>0) return "UNSUITABLE";
    return "N/A";
}

// Real-time safety gate: determines if a scheduler group is eligible to be BEST
static bool isEligibleForBest(const std::vector<const ahs::benchmark::BenchmarkRunResult*>& vec, double meanMiss) {
    if (meanMiss > 0) return false; // deadline requirement fails
    // Check feasibility: if workload is real-time (utilization present) and analysis says NOT_SCHEDULABLE, ineligible
    for (auto* r : vec) {
        // Workload Utilization present indicates real-time
        bool isRealTime = r->metrics.workloadUtilization.has_value();
        if (!isRealTime) continue;
        std::string status;
        if (r->spec.scheduler == "gedf") status = r->metrics.gedfStatus;
        else if (r->spec.scheduler == "edf" && r->spec.cores == 1) status = r->metrics.edfStatus;
        else if (r->spec.scheduler == "rm" && r->spec.cores == 1) status = r->metrics.rmStatus;
        if (status == "NOT_SCHEDULABLE" || status == "INVALID_INPUT") {
            // For real-time workloads, a scheduler that is proven not schedulable must not win
            // However INVALID_INPUT means workload not valid for analysis -> not gate
            if (status == "NOT_SCHEDULABLE") return false;
        }
        // Also check feasibility verdict where available (G-EDF)
        if (r->metrics.feasibility == "DISCREPANCY") return false;
    }
    return true;
}

std::vector<ComparisonRow> BenchmarkComparison::compareByScheduler(const std::vector<BenchmarkRunResult>& runs) {
    auto groups = matchedGroups<std::string>(runs, [](const auto& spec) { return spec.scheduler; },
        [](const auto& s) { return std::make_tuple(s.profile, s.workloadHash, s.cores, s.seed, s.repetition); });
    std::vector<ComparisonRow> rows;
    for (auto& kv: groups) {
        auto& vec = kv.second;
        ComparisonRow row;
        row.scheduler = kv.first;
        row.display = vec[0]->spec.schedulerDisplay;
        row.profile = vec[0]->spec.profile;
        row.cores = vec[0]->spec.cores;
        row.runs = (int)vec.size();
        double sumTime=0, sumUtil=0, sumMiss=0, sumMigr=0, sumSteal=0, sumSwitch=0, sumSuccess=0;
        for (auto* rr: vec) {
            sumTime += rr->metrics.totalTime;
            sumUtil += rr->metrics.capacityUtilization;
            sumMiss += rr->metrics.missedDeadlines;
            sumMigr += rr->metrics.migrations;
            sumSteal += rr->metrics.steals;
            sumSwitch += rr->metrics.contextSwitches;
            if (rr->metrics.derivedSuccessRate) {
                sumSuccess += *rr->metrics.derivedSuccessRate;
                ++row.assessedRuns;
            }
        }
        row.meanTotalTime = sumTime / vec.size();
        row.meanUtilization = sumUtil / vec.size();
        row.meanMissed = sumMiss / vec.size();
        row.meanMigrations = sumMigr / vec.size();
        row.meanSteals = sumSteal / vec.size();
        row.meanContextSwitches = sumSwitch / vec.size();
        if (row.assessedRuns) row.meanSuccessRate = sumSuccess / row.assessedRuns;
        row.rawTotalTime = row.meanTotalTime;
        row.rawMissed = row.meanMissed;
        rows.push_back(row);
    }
    // Score (deterministic, uses actual measured metrics)
    for (auto& r: rows) r.score = scoreRow(r, rows);
    // Real-time safety gate: find best only among eligible (valid->successful->feasibility->deadline)
    double best = 1e9;
    bool hasEligible=false;
    for (size_t i=0;i<rows.size();++i) {
        // Find corresponding vec for eligibility check
        auto it = groups.find(rows[i].scheduler);
        bool eligible = false;
        if (it != groups.end()) eligible = isEligibleForBest(it->second, rows[i].meanMissed);
        if (eligible) {
            hasEligible=true;
            best = std::min(best, rows[i].score);
        }
    }
    if (!hasEligible) {
        // No eligible, fall back to deadline-only best
        for (auto& r: rows) best = std::min(best, r.score);
    }
    for (auto& r: rows) {
        auto it = groups.find(r.scheduler);
        bool eligible = it != groups.end() ? isEligibleForBest(it->second, r.meanMissed) : false;
        if (!eligible && r.meanMissed==0) {
            // Feasibility failed -> UNSUITABLE even if deadline met
            r.suitability = "UNSUITABLE";
        } else {
            r.suitability = suitabilityOf(r, best, 0);
            if (!eligible && r.suitability=="BEST") r.suitability="UNSUITABLE";
        }
    }
    // Ensure deterministic ordering: score ascending, then scheduler name
    std::sort(rows.begin(), rows.end(), [](auto& a, auto& b){
        if (std::fabs(a.score - b.score) > 1e-9) return a.score < b.score;
        return a.scheduler < b.scheduler;
    });
    return rows;
}

std::vector<ComparisonRow> BenchmarkComparison::compareByCores(const std::vector<BenchmarkRunResult>& runs) {
    auto groups = matchedGroups<int>(runs, [](const auto& spec) { return spec.cores; },
        [](const auto& s) { return std::make_tuple(s.profile, s.workloadHash, s.scheduler, s.seed, s.repetition); });
    std::vector<ComparisonRow> rows;
    for (auto& kv: groups) {
        auto& vec = kv.second;
        ComparisonRow row;
        row.cores = kv.first;
        row.scheduler = vec[0]->spec.scheduler;
        row.display = vec[0]->spec.schedulerDisplay;
        row.profile = vec[0]->spec.profile;
        row.runs = (int)vec.size();
        double sumTime=0, sumUtil=0, sumMiss=0, sumMigr=0, sumSteal=0, sumSwitch=0;
        for (auto* rr: vec) {
            sumTime += rr->metrics.totalTime;
            sumUtil += rr->metrics.capacityUtilization;
            sumMiss += rr->metrics.missedDeadlines;
            sumMigr += rr->metrics.migrations;
            sumSteal += rr->metrics.steals;
            sumSwitch += rr->metrics.contextSwitches;
        }
        row.meanTotalTime = sumTime / vec.size();
        row.meanUtilization = sumUtil / vec.size();
        row.meanMissed = sumMiss / vec.size();
        row.meanMigrations = sumMigr / vec.size();
        row.meanSteals = sumSteal / vec.size();
        row.meanContextSwitches = sumSwitch / vec.size();
        rows.push_back(row);
    }
    for (auto& r: rows) r.score = scoreRow(r, rows);
    std::sort(rows.begin(), rows.end(), [](auto& a, auto& b){ return a.cores < b.cores; });
    return rows;
}

} // namespace benchmark
} // namespace ahs
