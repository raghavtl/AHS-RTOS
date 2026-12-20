#include "MultiCoreScheduler.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <sstream>

#include "../classification/WorkloadClassifier.h"
#include "../realtime/EDFAnalyzer.h"
#include "../realtime/RMAnalyzer.h"
#include "../realtime/SchedulabilityAnalyzer.h"
#include "FCFSScheduler.h"
#include "SJFScheduler.h"
#include "PriorityScheduler.h"
#include "RoundRobinScheduler.h"
#include "EDFScheduler.h"
#include "RMScheduler.h"
#include "HybridScheduler.h"
#include "../workload/Workload.h"

namespace ahs {

// ============================================================================
// CoreLoadInfo
// ============================================================================

double CoreLoadInfo::overallUtilization() const {
    if (busyTime + idleTime == 0) return 0.0;
    return static_cast<double>(busyTime) / static_cast<double>(busyTime + idleTime);
}

// ============================================================================
// MultiCoreScheduler Implementation
// ============================================================================

MultiCoreScheduler::MultiCoreScheduler(
    const Workload& workload,
    std::size_t coreCount,
    std::function<HybridPolicy(std::size_t)> policyMap,
    double cpuBoundRatio,
    double ioBoundRatio)
{
    if (coreCount == 0) {
        throw std::invalid_argument("core count must be >= 1");
    }

    if (workload.taskCount() == 0) {
        decision_.selectedPolicy = HybridPolicy::NONE;
        decision_.reason = "empty workload: no tasks to schedule";
        valid_ = false;
        return;
    }

    // Single-core mode (coreCount == 1): behave like HybridScheduler
    if (coreCount == 1) {
        auto hybrid = std::make_unique<HybridScheduler>(workload, 1, cpuBoundRatio, ioBoundRatio);
        if (!hybrid->isValid()) {
            decision_ = hybrid->getDecision();
            profile_ = hybrid->getProfile();
            valid_ = false;
            return;
        }
        decision_ = hybrid->getDecision();
        profile_ = hybrid->getProfile();
        if (policyMap) decision_.selectedPolicy = policyMap(0);
        selectedScheduler_ = makeHybridScheduler(decision_.selectedPolicy);
        valid_ = (selectedScheduler_ != nullptr);

        CoreLoadInfo load;
        load.coreId = 0;
        load.busyTime = 0;
        load.idleTime = 0;
        load.utilization = 0.0;
        load.readyTaskCount = 0;
        load.runningTaskCount = 0;
        coreLoads_.push_back(load);

        corePolicyMap_[0] = decision_.selectedPolicy;
        return;
    }

    // Multi-Core Mode (coreCount > 1)
    WorkloadClassifier classifier(cpuBoundRatio, ioBoundRatio);
    const auto classification = classifier.classify(workload, coreCount);

    if (!classification.valid) {
        decision_.selectedPolicy = HybridPolicy::NONE;
        decision_.reason = "invalid workload: " + classification.reason;
        valid_ = false;
        return;
    }

    SchedulabilityAnalyzer schedulability;

    // Build a periodic-only workload for schedulability analysis.
    // Non-periodic tasks (period=0 or deadline=0) cause checkRealtimeTask
    // to reject the entire workload, so we must filter them out.
    Workload periodicOnly;
    for (const auto& task : workload) {
        if (task.getPeriod() > 0 && task.getDeadline() > 0) {
            periodicOnly.addTask(task);
        }
    }

    const auto edfAnalysis = periodicOnly.taskCount() > 0
        ? schedulability.analyze(periodicOnly, RealtimePolicy::EDF)
        : AnalysisResult{};
    const auto rmAnalysis = periodicOnly.taskCount() > 0
        ? schedulability.analyze(periodicOnly, RealtimePolicy::RATE_MONOTONIC)
        : AnalysisResult{};

    profile_ = buildWorkloadProfile(classification, edfAnalysis, rmAnalysis, workload, coreCount);

    // Balanced execution initially owns task IDs modulo core count. Use
    // those same task groups for policy configuration; actual dispatches
    // and transfers are recorded independently by the engine.
    std::vector<Workload> coreWorkloads(coreCount);
    for (const Task& task : workload) {
        coreWorkloads[static_cast<std::size_t>(task.getId()) % coreCount].addTask(task);
    }
    for (std::size_t core = 0; core < coreCount; ++core) {
        const auto& assigned = coreWorkloads[core];
        const auto local = classifier.classify(assigned);
        auto policy = HybridPolicy::FCFS;
        if (local.realTimePresent) {
            const auto localRm = schedulability.analyze(assigned, RealtimePolicy::RATE_MONOTONIC);
            policy = localRm.schedulable() && local.totalIoExecution == 0
                ? HybridPolicy::RATE_MONOTONIC : HybridPolicy::EDF;
        } else if (local.prioritiesDistinct) {
            policy = HybridPolicy::PRIORITY;
        } else if (local.computeMix == ComputeMix::IO_BOUND) {
            policy = HybridPolicy::SJF;
        } else if (local.computeMix == ComputeMix::MIXED) {
            policy = HybridPolicy::ROUND_ROBIN;
        }
        if (policyMap) policy = policyMap(core);

        corePolicyMap_[core] = policy;
        profile_.perCoreTaskCount[core] = local.taskCount;
        profile_.perCoreCpuExecution[core] = local.totalCpuExecution;
        profile_.perCoreIoExecution[core] = local.totalIoExecution;
        profile_.perCorePolicy[core] = policy;
    }

    // Build core load info
    coreLoads_.resize(coreCount);
    for (std::size_t core = 0; core < coreCount; ++core) {
        coreLoads_[core].coreId = core;
        coreLoads_[core].busyTime = 0;
        coreLoads_[core].idleTime = 0;
        coreLoads_[core].utilization = 0.0;
        coreLoads_[core].readyTaskCount = 0;
        coreLoads_[core].runningTaskCount = 0;
    }

    // Build the decision
    // Use EDF as the sentinel policy for multi-core mode (not a real enum value)
    // and encode the core count in the reason string instead
    decision_.selectedPolicy = HybridPolicy::EDF; // use EDF as multi-core marker
    decision_.realTimeSafe = !profile_.realTimePresent;

    // Build reason
    std::ostringstream reason;
    reason << "Multi-core scheduling: " << coreCount << " cores with per-core policy assignment\n";
    reason << "Profile: " << profile_.taskCount << " tasks, "
           << profile_.totalCpuExecution << " CPU, " << profile_.totalIoExecution << " I/O; ";
    reason << "utilization=" << profile_.totalUtilization;

    if (profile_.realTimePresent) {
        reason << ", real-time=" << (profile_.realTimePresent ? "YES" : "NO");
    }
    if (profile_.allPeriodicRealTime) {
        reason << ", all-periodic-RM=" << (profile_.allPeriodicRealTime ? "YES" : "NO");
    }
    reason << "\nPer-core policies:\n";
    for (const auto& [coreId, policy] : corePolicyMap_) {
        reason << "  Core " << coreId << ": " << hybridPolicyName(policy) << "\n";
    }

    decision_.reason = reason.str();

    if (!corePolicyMap_.empty()) {
        selectedScheduler_ = makeHybridScheduler(corePolicyMap_.begin()->second);
    }

    // Build per-core schedulers based on assigned policies
    perCoreSchedulers_.resize(coreCount);
    for (std::size_t core = 0; core < coreCount; ++core) {
        auto it = corePolicyMap_.find(core);
        HybridPolicy policy = (it != corePolicyMap_.end()) ? it->second : HybridPolicy::FCFS;
        perCoreSchedulers_[core] = makeHybridScheduler(policy);
    }

    valid_ = selectedScheduler_ && std::all_of(perCoreSchedulers_.begin(), perCoreSchedulers_.end(),
        [](const auto& scheduler) { return scheduler != nullptr; });
}

std::string MultiCoreScheduler::name() const {
    if (!valid_) {
        return "MultiCore (invalid)";
    }
    std::ostringstream n;
    n << "MultiCore[" << profile_.coreCount << " cores]";
    return n.str();
}

const Task* MultiCoreScheduler::selectNextTask(
    const std::vector<const Task*>& eligibleTasks) const {

    if (!valid_ || !selectedScheduler_) {
        return nullptr;
    }

    if (eligibleTasks.empty()) {
        return nullptr;
    }

    // Single-core fallback
    if (profile_.coreCount <= 1) {
        return selectedScheduler_->selectNextTask(eligibleTasks);
    }

    // Multi-core dispatch: delegate to selected scheduler
    return selectedScheduler_->selectNextTask(eligibleTasks);
}

const Task* MultiCoreScheduler::selectNextTaskForCore(
    const std::vector<const Task*>& eligibleTasks,
    std::size_t coreId) const {

    if (!valid_ || eligibleTasks.empty()) {
        return nullptr;
    }

    // Single-core fallback
    if (profile_.coreCount <= 1 || coreId >= perCoreSchedulers_.size()) {
        return selectNextTask(eligibleTasks);
    }

    // Dispatch using the per-core scheduler assigned to this core
    const auto& scheduler = perCoreSchedulers_[coreId];
    if (scheduler) {
        return scheduler->selectNextTask(eligibleTasks);
    }

    // Fallback to the default scheduler
    return selectedScheduler_ ? selectedScheduler_->selectNextTask(eligibleTasks) : nullptr;
}

int MultiCoreScheduler::quantumForCore(std::size_t core) const {
    if (core < perCoreSchedulers_.size() && perCoreSchedulers_[core])
        return perCoreSchedulers_[core]->getQuantum();
    return selectedScheduler_ ? selectedScheduler_->getQuantum() : 0;
}

int MultiCoreScheduler::getQuantum() const {
    // A scalar quantum describes the run only when it is uniform.
    const int quantum = quantumForCore(0);
    for (std::size_t c = 1; c < perCoreSchedulers_.size(); ++c)
        if (quantumForCore(c) != quantum) return 0;
    return quantum;
}

std::string MultiCoreScheduler::policyNameForCore(std::size_t core) const {
    if (core < perCoreSchedulers_.size() && perCoreSchedulers_[core])
        return perCoreSchedulers_[core]->name();
    return selectedScheduler_ ? selectedScheduler_->name() : name();
}
std::optional<long long> MultiCoreScheduler::preemptionRank(const Task& task, std::size_t core) const {
    if (core < perCoreSchedulers_.size() && perCoreSchedulers_[core])
        return perCoreSchedulers_[core]->preemptionRank(task, core);
    return selectedScheduler_ ? selectedScheduler_->preemptionRank(task, core) : std::nullopt;
}
bool MultiCoreScheduler::sharedPreemptionOrder() const {
    if (corePolicyMap_.empty()) return false;
    const auto policy = corePolicyMap_.begin()->second;
    return std::all_of(corePolicyMap_.begin(), corePolicyMap_.end(),
                       [policy](const auto& entry) { return entry.second == policy; });
}
void MultiCoreScheduler::reset() const {
    if (selectedScheduler_) selectedScheduler_->reset();
    for (const auto& scheduler : perCoreSchedulers_)
        if (scheduler) scheduler->reset();
}
void MultiCoreScheduler::onTaskReady(const Task* task) const {
    if (selectedScheduler_) selectedScheduler_->onTaskReady(task);
    for (const auto& scheduler : perCoreSchedulers_)
        if (scheduler) scheduler->onTaskReady(task);
}

const HybridDecision& MultiCoreScheduler::getDecision() const {
    return decision_;
}

const WorkloadProfile& MultiCoreScheduler::getProfile() const {
    return profile_;
}

const std::vector<CoreLoadInfo>& MultiCoreScheduler::getCoreLoads() const {
    return coreLoads_;
}

bool MultiCoreScheduler::isValid() const {
    return valid_;
}

HybridPolicy MultiCoreScheduler::getCorePolicy(std::size_t coreId) const {
    auto it = corePolicyMap_.find(coreId);
    if (it != corePolicyMap_.end()) {
        return it->second;
    }
    return decision_.selectedPolicy;
}

const std::map<std::size_t, HybridPolicy>& MultiCoreScheduler::getCorePolicyMap() const {
    return corePolicyMap_;
}

// ============================================================================
// Factory functions
// ============================================================================

std::unique_ptr<Scheduler> makeMultiCoreScheduler(
    const Workload& workload,
    std::size_t coreCount) {

    if (coreCount == 1) {
        return makeHybridScheduler(workload, 1);
    }

    std::function<HybridPolicy(std::size_t)> defaultMap = [](std::size_t coreId) -> HybridPolicy {
        switch (coreId % 6) {
            case 0: return HybridPolicy::FCFS;
            case 1: return HybridPolicy::SJF;
            case 2: return HybridPolicy::PRIORITY;
            case 3: return HybridPolicy::ROUND_ROBIN;
            case 4: return HybridPolicy::EDF;
            case 5: return HybridPolicy::RATE_MONOTONIC;
            default: return HybridPolicy::FCFS;
        }
    };

    return std::make_unique<MultiCoreScheduler>(
        workload, coreCount, defaultMap, 2.0, 0.5);
}

std::unique_ptr<Scheduler> makeMultiCoreScheduler(
    const Workload& workload,
    std::size_t coreCount,
    std::function<HybridPolicy(std::size_t)> policyMap) {

    if (coreCount == 1) {
        return makeHybridScheduler(workload, 1);
    }

    return std::make_unique<MultiCoreScheduler>(
        workload, coreCount, policyMap, 2.0, 0.5);
}

std::unique_ptr<Scheduler> makeMultiCoreScheduler(
    const Workload& workload,
    std::size_t coreCount,
    std::function<HybridPolicy(std::size_t)> policyMap,
    double cpuBoundRatio,
    double ioBoundRatio) {

    if (coreCount == 1) {
        return makeHybridScheduler(workload, 1);
    }

    return std::make_unique<MultiCoreScheduler>(
        workload, coreCount, policyMap, cpuBoundRatio, ioBoundRatio);
}

// ============================================================================
// Default policy map free function
// ============================================================================

HybridPolicy defaultPolicyMap(std::size_t coreId, std::size_t coreCount,
                               const WorkloadProfile& profile) {
    (void)coreCount; (void)profile;

    switch (coreId % 6) {
        case 0: return HybridPolicy::FCFS;
        case 1: return HybridPolicy::SJF;
        case 2: return HybridPolicy::PRIORITY;
        case 3: return HybridPolicy::ROUND_ROBIN;
        case 4: return HybridPolicy::EDF;
        case 5: return HybridPolicy::RATE_MONOTONIC;
        default: return HybridPolicy::FCFS;
    }
}

// ============================================================================
// Work-stealing hint
// ============================================================================

bool shouldStealFrom(std::size_t fromCore, std::size_t toCore,
                     const std::vector<CoreLoadInfo>& coreLoads) {
    if (fromCore >= coreLoads.size() || toCore >= coreLoads.size()) {
        return false;
    }

    double fromUtil = coreLoads[fromCore].overallUtilization();
    double toUtil = coreLoads[toCore].overallUtilization();

    return (fromUtil - toUtil) > 0.25;
}

} // namespace ahs
