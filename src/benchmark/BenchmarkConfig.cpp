#include "BenchmarkConfig.h"
#include "BenchmarkProfile.h"
#include "../application/SchedulerNames.h"
#include "../execution/ExecutionEngine.h"
#include <algorithm>
#include <sstream>
#include <limits>
#include <set>

namespace ahs {
namespace benchmark {

std::vector<std::string> defaultSchedulers() {
    return {"fcfs","sjf","priority","rr","edf","rm","gedf"};
}
std::vector<int> defaultCores() {
    return {1,2,4};
}
std::vector<std::string> defaultProfiles() {
    return {"cpu-bound","io-bound","balanced"};
}

BenchmarkConfig BenchmarkConfig::defaultConfig() {
    BenchmarkConfig cfg;
    cfg.benchmarkId = "";
    cfg.profiles = defaultProfiles();
    cfg.schedulers = defaultSchedulers();
    cfg.cores = defaultCores();
    cfg.seeds = {42};
    cfg.repetitions = 1;
    cfg.taskCount = 5;
    cfg.utilizationTarget = -1.0;
    cfg.outputDir = "benchmark_results";
    cfg.baseSeed = 42;
    return cfg;
}

std::vector<std::string> BenchmarkConfig::effectiveProfiles() const {
    if (!profiles.empty()) return profiles;
    return {"balanced"};
}
std::vector<std::string> BenchmarkConfig::effectiveSchedulers() const {
    if (!schedulers.empty()) return schedulers;
    return defaultSchedulers();
}
std::vector<int> BenchmarkConfig::effectiveCores() const {
    if (!cores.empty()) return cores;
    return defaultCores();
}
std::vector<int> BenchmarkConfig::effectiveSeeds() const {
    if (!seeds.empty()) return seeds;
    return {baseSeed};
}

int BenchmarkConfig::totalRuns() const {
    if (repetitions <= 0) {
        return 0;
    }
    constexpr auto maxCount = static_cast<std::size_t>(std::numeric_limits<int>::max());
    std::size_t count = static_cast<std::size_t>(repetitions);
    for (const auto factor : {effectiveProfiles().size(), effectiveSchedulers().size(),
                             effectiveCores().size(), effectiveSeeds().size()}) {
        if (factor != 0 && count > maxCount / factor) {
            return std::numeric_limits<int>::max();
        }
        count *= factor;
    }
    return static_cast<int>(count);
}

bool BenchmarkConfig::validate(std::string& error) const {
    if (taskCount <=0) { error="taskCount must be positive"; return false; }
    if (repetitions <=0) { error="repetitions must be >=1"; return false; }
    if (taskCount > 100) { error="taskCount too large (max 100)"; return false; }
    auto profs = effectiveProfiles();
    for (auto& p: profs) {
        if (!findProfile(p)) { error="unknown workload profile: "+p; return false; }
    }
    auto sch = effectiveSchedulers();
    if (sch.empty()) { error="scheduler set must not be empty"; return false; }
    for (auto& s: sch) {
        // accept public ids + historic phase aliases for compatibility, but user-facing should be public
        std::string id = ahs::app::apiSchedulerId(s);
        // Check via parseSchedulerId logic: we replicate allowed ids
        bool ok=false;
        // use known list from SchedulerNames public + aliases
        std::vector<std::string> allowed = {"lowestid","fcfs","sjf","priority","rr","rr4","edf","rm","adaptive","hybrid","balanced-hybrid","gedf","g-edf","global-edf","phase13","phase14","phase15","phase16","phase17"};
        for (auto& a: allowed) if (a==s || a==id) { ok=true; break; }
        // also check if schedulerDisplayName would be known?
        if (!ok) { error="unknown scheduler: "+s; return false; }
    }
    auto coresVec = effectiveCores();
    if (coresVec.empty()) { error="cores must not be empty"; return false; }
    for (int c: coresVec) {
        if (c<1 || c> (int)ahs::kMaxSimulatedCores) { error="core count must be 1..64, got "+std::to_string(c); return false; }
    }
    auto seedsVec = effectiveSeeds();
    if (seedsVec.empty()) { error="seeds must not be empty"; return false; }
    if (utilizationTarget != -1.0 && !(utilizationTarget>0)) { error="utilizationTarget must be positive"; return false; }
    if (totalRuns() > 10000) { error="experiment matrix too large (>10000 runs)"; return false; }
    return true;
}

std::string BenchmarkConfig::effectiveBenchmarkId() const {
    if (!benchmarkId.empty()) return benchmarkId;
    std::ostringstream oss;
    oss << "BM-" << baseSeed << "-" << taskCount << "-";
    auto p = effectiveProfiles();
    if (!p.empty()) {
        oss << p.front();
        for (size_t i=1;i<p.size();++i) { oss << "+" << p[i]; }
    }
    return oss.str();
}

std::string BenchmarkConfig::canonicalString() const {
    std::ostringstream oss;
    oss << "benchmarkId=" << effectiveBenchmarkId() << ";";
    oss << "profiles=";
    auto p = effectiveProfiles();
    for (size_t i=0;i<p.size();++i) { if(i) oss<<","; oss<<p[i]; }
    oss << ";schedulers=";
    auto s = effectiveSchedulers();
    for (size_t i=0;i<s.size();++i) { if(i) oss<<","; oss<<s[i]; }
    oss << ";cores=";
    auto c = effectiveCores();
    for (size_t i=0;i<c.size();++i) { if(i) oss<<","; oss<<c[i]; }
    oss << ";seeds=";
    auto se = effectiveSeeds();
    for (size_t i=0;i<se.size();++i) { if(i) oss<<","; oss<<se[i]; }
    oss << ";taskCount=" << taskCount << ";reps=" << repetitions;
    if (utilizationTarget>0) oss << ";util=" << utilizationTarget;
    return oss.str();
}

} // namespace benchmark
} // namespace ahs
