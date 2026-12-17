#include "WorkloadGenerator.h"
#include "BenchmarkProfile.h"
#include <algorithm>
#include <cmath>
#include <sstream>
#include <iomanip>
#include <stdexcept>
#include <numeric>
#include <functional>
#include <random>

namespace ahs {
namespace benchmark {

int GeneratedTask::cpuDemand() const {
    int total = 0;
    for (auto& p : phases) if (p.first == PhaseType::CPU) total += p.second;
    return total;
}
int GeneratedTask::ioDemand() const {
    int total = 0;
    for (auto& p : phases) if (p.first == PhaseType::IO) total += p.second;
    return total;
}
double GeneratedTask::utilization() const {
    return period > 0 ? static_cast<double>(cpuDemand()) / static_cast<double>(period) : 0.0;
}

namespace {
static const std::vector<int> kPeriodPool = {10,15,20,25,30,40,50};

int roundFair(double value, std::mt19937& rng) {
    int whole = static_cast<int>(value);
    double frac = value - whole;
    std::uniform_real_distribution<double> dist(0.0,1.0);
    return whole + (dist(rng) < frac ? 1 : 0);
}

std::vector<int> splitWork(int total, int parts, std::mt19937& rng) {
    if (total <= 0) return {1};
    parts = std::max(1, std::min(parts, total));
    if (parts == 1) return {total};
    std::vector<int> boundaries;
    std::uniform_int_distribution<int> dist(1, total-1);
    // deterministic sampling without replacement via set
    std::vector<int> pool;
    for (int i=1;i<total;++i) pool.push_back(i);
    std::shuffle(pool.begin(), pool.end(), rng);
    boundaries.assign(pool.begin(), pool.begin()+parts-1);
    std::sort(boundaries.begin(), boundaries.end());
    std::vector<int> result;
    int prev=0;
    for (int b: boundaries) { result.push_back(b-prev); prev=b; }
    result.push_back(total-prev);
    return result;
}

GeneratedTask buildTask(int taskId, int cpuWork, int ioWork, std::mt19937& rng, bool staggered, const std::function<int()>& periodGen, double deadlineFactor) {
    // deadlineFactor 1.0 = tight, 2.0 = loose
    int deadline = std::max(1, static_cast<int>(std::round(cpuWork * deadlineFactor)));
    int period = deadline;
    int priority = std::uniform_int_distribution<int>(1,10)(rng);
    int arrival = 0;
    if (periodGen) {
        period = periodGen();
        deadline = period;
        // deadline-sensitive uses deadline = period (tight)
    }
    if (staggered) {
        arrival = std::uniform_int_distribution<int>(0, std::max(1, period/4)-1)(rng);
        if (arrival<0) arrival=0;
    }
    // Allow override for deadline sensitive handled outside
    // Split
    int cpuSplits = std::uniform_int_distribution<int>(1,3)(rng);
    int ioSplits = 0;
    if (ioWork>0) ioSplits = std::uniform_int_distribution<int>(1,2)(rng);
    auto cpuParts = splitWork(cpuWork, cpuSplits, rng);
    std::vector<int> ioParts;
    if (ioWork>0) ioParts = splitWork(ioWork, ioSplits, rng);
    std::vector<std::pair<PhaseType,int>> phases;
    size_t ci=0, ii=0;
    phases.emplace_back(PhaseType::CPU, cpuParts[ci++]);
    if (!ioParts.empty()) { phases.emplace_back(PhaseType::IO, ioParts[ii++]); }
    while (ci < cpuParts.size() || ii < ioParts.size()) {
        if (ci < cpuParts.size()) phases.emplace_back(PhaseType::CPU, cpuParts[ci++]);
        if (ii < ioParts.size()) phases.emplace_back(PhaseType::IO, ioParts[ii++]);
    }
    GeneratedTask t;
    t.id = taskId;
    t.arrival = arrival;
    t.priority = priority;
    t.deadline = deadline;
    t.period = period;
    t.wcet = cpuWork;
    t.phases = phases;
    return t;
}

// General (non real-time)
std::vector<GeneratedTask> generateGeneral(const GenConfig& cfg, std::mt19937& rng) {
    double totalIo = 0;
    if (cfg.ioFraction > 0) {
        totalIo = std::round(cfg.totalCpu * cfg.ioFraction / (1.0 - cfg.ioFraction));
        // use roundFair for deterministic
    }
    int totalIoInt = static_cast<int>(totalIo);
    // weights
    std::vector<double> weights;
    std::uniform_real_distribution<double> wdist(0.5,1.5);
    for (int i=0;i<cfg.taskCount;++i) weights.push_back(wdist(rng));
    // For imbalanced: make first task heavy
    if (cfg.multicoreImbalanced && !weights.empty()) {
        weights[0] = 3.0;
        // renormalize others small
        for (size_t i=1;i<weights.size();++i) weights[i]=0.5 + wdist(rng)*0.5;
    }
    double wsum = std::accumulate(weights.begin(), weights.end(), 0.0);
    int cpuSoFar=0, ioSoFar=0;
    std::vector<GeneratedTask> tasks;
    for (int i=0;i<cfg.taskCount;++i) {
        int cpuWork = roundFair(cfg.totalCpu * weights[i]/wsum, rng);
        int ioWork = roundFair(totalIoInt * weights[i]/wsum, rng);
        if (i==cfg.taskCount-1) {
            cpuWork = std::max(1, cfg.totalCpu - cpuSoFar);
            ioWork = std::max(0, totalIoInt - ioSoFar);
        }
        cpuSoFar+=cpuWork;
        ioSoFar+=ioWork;
        // bursty arrivals: groups of 3 share arrival
        bool useStaggered = cfg.staggered;
        // bursty handled via post-arrival override
        auto task = buildTask(i+1, cpuWork, ioWork, rng, useStaggered, nullptr, 2.0);
        task.deadline = 0;
        task.period = 0;
        tasks.push_back(task);
    }
    // bursty arrival override: cluster tasks
    if (cfg.bursty) {
        int burstStart=0;
        for (size_t i=0;i<tasks.size();++i) {
            if (i%3==0 && i!=0) burstStart += std::uniform_int_distribution<int>(5,10)(rng);
            tasks[i].arrival = burstStart;
        }
    }
    return tasks;
}

// Real-time
std::vector<GeneratedTask> generateRealTime(const GenConfig& cfg, std::mt19937& rng) {
    std::vector<double> uWeights;
    std::uniform_real_distribution<double> wdist(0.5,1.5);
    for (int i=0;i<cfg.taskCount;++i) uWeights.push_back(wdist(rng));
    if (cfg.multicoreImbalanced && !uWeights.empty()) {
        uWeights[0]=3.0;
        for (size_t i=1;i<uWeights.size();++i) uWeights[i]=0.5 + wdist(rng)*0.5;
    }
    double usum = std::accumulate(uWeights.begin(), uWeights.end(), 0.0);
    std::vector<GeneratedTask> tasks;
    for (int i=0;i<cfg.taskCount;++i) {
        double targetU = cfg.utilization * uWeights[i]/usum;
        int period = kPeriodPool[std::uniform_int_distribution<int>(0, (int)kPeriodPool.size()-1)(rng)];
        // deadline-sensitive: use shorter periods
        if (cfg.deadlineSensitive) {
            // prefer short periods for deadline pressure
            std::vector<int> shortPool = {10,15,20};
            period = shortPool[std::uniform_int_distribution<int>(0,2)(rng)];
        }
        int wcet = std::max(1, (int)std::round(targetU * period));
        int cpuWork = wcet;
        int ioWork = roundFair(cpuWork * cfg.ioFraction / (1.0 - cfg.ioFraction), rng);
        int deadline = period;
        int priority = std::uniform_int_distribution<int>(1,10)(rng);
        int arrival=0;
        if (cfg.staggered || cfg.bursty) {
            if (cfg.bursty) {
                // bursty will override later
            } else {
                arrival = std::uniform_int_distribution<int>(0, std::max(1, period/4)-1)(rng);
            }
        }
        // Build task with forced period/deadline/priority/arrival
        // replicate _build_task with forced
        int cpuSplits = std::uniform_int_distribution<int>(1,3)(rng);
        int ioSplits = 0;
        if (ioWork>0) ioSplits = std::uniform_int_distribution<int>(1,2)(rng);
        auto cpuParts = splitWork(cpuWork, cpuSplits, rng);
        std::vector<int> ioParts;
        if (ioWork>0) ioParts = splitWork(ioWork, ioSplits, rng);
        std::vector<std::pair<PhaseType,int>> phases;
        size_t ci=0, ii=0;
        phases.emplace_back(PhaseType::CPU, cpuParts[ci++]);
        if (!ioParts.empty()) phases.emplace_back(PhaseType::IO, ioParts[ii++]);
        while (ci < cpuParts.size() || ii < ioParts.size()) {
            if (ci < cpuParts.size()) phases.emplace_back(PhaseType::CPU, cpuParts[ci++]);
            if (ii < ioParts.size()) phases.emplace_back(PhaseType::IO, ioParts[ii++]);
        }
        GeneratedTask t;
        t.id = i+1;
        t.arrival = arrival;
        t.priority = priority;
        t.deadline = deadline;
        t.period = period;
        t.wcet = cpuWork;
        t.phases = phases;
        tasks.push_back(t);
    }
    if (cfg.bursty) {
        int burstStart=0;
        for (size_t i=0;i<tasks.size();++i) {
            if (i%3==0 && i!=0) burstStart += std::uniform_int_distribution<int>(5,10)(rng);
            tasks[i].arrival = burstStart;
        }
    }
    return tasks;
}

// Mixed: half real-time, half best-effort
std::vector<GeneratedTask> generateMixed(const GenConfig& cfg, std::mt19937& rng) {
    // cfg.mixed true: first half real-time, second half general
    int half = cfg.taskCount/2;
    if (half==0) half=1;
    GenConfig rtCfg = cfg;
    rtCfg.taskCount = half;
    rtCfg.realTime = true;
    rtCfg.mixed = false;
    GenConfig beCfg = cfg;
    beCfg.taskCount = cfg.taskCount - half;
    beCfg.realTime = false;
    beCfg.mixed = false;
    auto rtTasks = generateRealTime(rtCfg, rng);
    auto beTasks = generateGeneral(beCfg, rng);
    // re-id second half
    for (size_t i=0;i<beTasks.size();++i) {
        beTasks[i].id = half + (int)i +1;
        // ensure best-effort has period 0? keep as generated (general gives period=deadline=2*cpu)
        // For best-effort we zero period/deadline to indicate non-real-time?
        // Keep period as deadline but mark as best-effort: set deadline = period = cpu*2 + maybe large
        // Actually general tasks currently have deadline=2*cpu, period same. For mixed we want non-real-time => period 0 ?
        // Keep period 0 to indicate not periodic
        beTasks[i].period = 0;
        beTasks[i].deadline = beTasks[i].cpuDemand()*2;
    }
    std::vector<GeneratedTask> all;
    all.reserve(rtTasks.size()+beTasks.size());
    all.insert(all.end(), rtTasks.begin(), rtTasks.end());
    all.insert(all.end(), beTasks.begin(), beTasks.end());
    // shuffle with seed? Keep order by id deterministic
    return all;
}

} // anonymous

WorkloadMetadata WorkloadGenerator::workloadMetadata(const std::vector<GeneratedTask>& tasks) {
    WorkloadMetadata meta;
    for (const auto& task : tasks) {
        meta.cpuDemand += task.cpuDemand();
        meta.ioDemand += task.ioDemand();
        if (task.period > 0 && task.deadline > 0) {
            meta.periodic = true;
            meta.realTime = true;
            meta.utilization += static_cast<double>(task.cpuDemand()) / static_cast<double>(task.period);
        }
    }
    return meta;
}

std::vector<GeneratedTask> WorkloadGenerator::generate(const GenConfig& cfg) {
    if (cfg.taskCount <= 0) throw std::invalid_argument("taskCount must be positive");
    if (cfg.totalCpu <= 0) throw std::invalid_argument("totalCpu must be positive");
    if (!(0.0 <= cfg.ioFraction && cfg.ioFraction < 1.0)) throw std::invalid_argument("ioFraction must be in [0,1)");
    if (!(cfg.utilization > 0.0)) throw std::invalid_argument("utilization must be positive");
    std::mt19937 rng(static_cast<uint32_t>(cfg.seed));
    if (cfg.mixed) {
        return generateMixed(cfg, rng);
    }
    if (cfg.realTime) {
        return generateRealTime(cfg, rng);
    } else {
        return generateGeneral(cfg, rng);
    }
}

std::string WorkloadGenerator::toFileText(const std::vector<GeneratedTask>& tasks) {
    std::ostringstream out;
    for (size_t i=0;i<tasks.size();++i) {
        const auto& t = tasks[i];
        if (t.phases.empty()) throw std::invalid_argument("task has no phases");
        out << "TASK " << t.id << "\n";
        out << "arrival=" << t.arrival << "\n";
        out << "priority=" << t.priority << "\n";
        out << "deadline=" << t.deadline << "\n";
        out << "period=" << t.period << "\n";
        out << "wcet=" << t.wcet << "\n";
        out << "phases=";
        for (size_t p=0;p<t.phases.size();++p) {
            if (p) out << ",";
            out << (t.phases[p].first == PhaseType::CPU ? "CPU" : "IO") << ":" << t.phases[p].second;
        }
        out << "\n";
        if (i+1 < tasks.size()) out << "\n";
    }
    out << "\n";
    return out.str();
}

std::string WorkloadGenerator::fileHash(const std::string& text) {
    // Simple deterministic hash: use std::hash then hex, but need cross-platform deterministic.
    // Implement FNV-1a 64-bit then hex.
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c: text) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    std::ostringstream oss;
    oss << std::hex << std::setw(16) << std::setfill('0') << h;
    std::string hex = oss.str();
    // return 12-char truncated like python
    if (hex.size()>12) hex = hex.substr(0,12);
    return hex;
}

std::string WorkloadGenerator::workloadId(const std::vector<GeneratedTask>& tasks, int seed) {
    std::string text = toFileText(tasks);
    std::string h = fileHash(text);
    return "WL-" + h + "-S" + std::to_string(seed);
}

GenConfig WorkloadGenerator::configForProfile(const std::string& profileId, int taskCount, int seed, double utilizationOverride) {
    if (!isValidProfile(profileId)) {
        throw std::invalid_argument("unknown profile: " + profileId);
    }
    GenConfig cfg;
    cfg.taskCount = taskCount >0 ? taskCount : 5;
    cfg.seed = seed;
    const auto* desc = findProfile(profileId);
    ProfileKind kind = desc ? desc->kind : ProfileKind::BALANCED;
    // defaults
    cfg.totalCpu = 60;
    cfg.ioFraction = 0.2;
    cfg.realTime = false;
    cfg.utilization = 0.6;
    cfg.staggered = false;
    cfg.bursty = false;
    cfg.multicoreImbalanced = false;
    cfg.deadlineSensitive = false;
    cfg.mixed = false;
    switch (kind) {
        case ProfileKind::CPU_BOUND:
            cfg.ioFraction = 0.0;
            cfg.totalCpu = 80;
            cfg.realTime = false;
            break;
        case ProfileKind::IO_BOUND:
            cfg.ioFraction = 0.6;
            cfg.totalCpu = 40;
            cfg.realTime = false;
            break;
        case ProfileKind::BALANCED:
            cfg.ioFraction = 0.3;
            cfg.totalCpu = 60;
            break;
        case ProfileKind::DEADLINE_SENSITIVE:
            cfg.ioFraction = 0.1;
            cfg.totalCpu = 50;
            cfg.realTime = true;
            cfg.utilization = 0.8;
            cfg.deadlineSensitive = true;
            break;
        case ProfileKind::LOW_UTILIZATION:
            cfg.ioFraction = 0.2;
            cfg.realTime = true;
            cfg.utilization = 0.25;
            cfg.totalCpu = 30;
            break;
        case ProfileKind::MEDIUM_UTILIZATION:
            cfg.ioFraction = 0.2;
            cfg.realTime = true;
            cfg.utilization = 0.6;
            break;
        case ProfileKind::HIGH_UTILIZATION:
            cfg.ioFraction = 0.2;
            cfg.realTime = true;
            cfg.utilization = 0.85;
            break;
        case ProfileKind::OVERLOADED:
            cfg.ioFraction = 0.2;
            cfg.realTime = true;
            cfg.utilization = 1.4;
            cfg.totalCpu = 60;
            break;
        case ProfileKind::STAGGERED_ARRIVAL:
            cfg.ioFraction = 0.2;
            cfg.staggered = true;
            cfg.realTime = false;
            break;
        case ProfileKind::BURSTY:
            cfg.ioFraction = 0.2;
            cfg.bursty = true;
            cfg.realTime = false;
            break;
        case ProfileKind::MULTICORE_BALANCED:
            cfg.ioFraction = 0.2;
            cfg.taskCount = taskCount>0?taskCount:8;
            cfg.totalCpu = 80;
            cfg.realTime = false;
            break;
        case ProfileKind::MULTICORE_IMBALANCED:
            cfg.ioFraction = 0.2;
            cfg.taskCount = taskCount>0?taskCount:8;
            cfg.totalCpu = 80;
            cfg.multicoreImbalanced = true;
            cfg.realTime = false;
            break;
        case ProfileKind::MIXED:
            cfg.ioFraction = 0.3;
            cfg.mixed = true;
            cfg.realTime = false; // mixed overrides
            cfg.utilization = 0.6;
            break;
    }
    if (utilizationOverride > 0) cfg.utilization = utilizationOverride;
    // ensure taskCount override
    if (taskCount>0) cfg.taskCount = taskCount;
    return cfg;
}

bool WorkloadGenerator::isValidProfile(const std::string& profileId) {
    return findProfile(profileId) != nullptr;
}

std::vector<GeneratedTask> WorkloadGenerator::generateForProfile(const std::string& profileId, int taskCount, int seed, double utilizationOverride) {
    auto cfg = configForProfile(profileId, taskCount, seed, utilizationOverride);
    return generate(cfg);
}

std::vector<GeneratedTask> WorkloadGenerator::validateOrThrow(const std::vector<GeneratedTask>& tasks) {
    // Basic validation mirrored from WorkloadParser rules
    for (auto& t: tasks) {
        if (t.id <=0) throw std::invalid_argument("task id must be positive");
        if (t.arrival <0 || t.priority <0 || t.deadline <0 || t.period <0 || t.wcet <0) throw std::invalid_argument("task fields must be >=0");
        if (t.phases.empty()) throw std::invalid_argument("task must have at least one phase");
        for (auto& p: t.phases) if (p.second <1) throw std::invalid_argument("phase duration must be >=1");
    }
    // duplicate check
    std::vector<int> ids;
    for (auto& t: tasks) ids.push_back(t.id);
    std::sort(ids.begin(), ids.end());
    for (size_t i=1;i<ids.size();++i) if (ids[i]==ids[i-1]) throw std::invalid_argument("duplicate task id");
    return tasks;
}

} // namespace benchmark
} // namespace ahs
