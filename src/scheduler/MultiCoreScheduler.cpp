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
    const auto classification = classifier.classify(workload);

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

    // Distribute tasks across cores and assign policies
    struct TaskCharacteristics {
        std::size_t taskIdx;
        long long cpuExecution;
        long long ioExecution;
        bool hasDeadline;
        bool hasPeriod;
        double utilization;
        int priority;
    };

    std::vector<TaskCharacteristics> taskChars;
    taskChars.reserve(workload.taskCount());

    for (std::size_t i = 0; i < workload.taskCount(); ++i) {
        const auto& task = workload[i];
        TaskCharacteristics tc;
        tc.taskIdx = i;
        tc.cpuExecution = cpuExecutionRequirement(task);
        tc.ioExecution = ioExecutionRequirement(task);
        tc.hasDeadline = task.getDeadline() > 0;
        tc.hasPeriod = task.getPeriod() > 0;
        if (tc.hasPeriod) {
            tc.utilization = taskUtilization(task);
        } else {
            tc.utilization = 0.0;
        }
        tc.priority = task.getPriority();
        taskChars.push_back(std::move(tc));
    }

    // Sort tasks by characteristic group for round-robin distribution
    std::sort(taskChars.begin(), taskChars.end(),
        [](const TaskCharacteristics& a, const TaskCharacteristics& b) {
            bool aHasPeriod = a.hasPeriod;
            bool bHasPeriod = b.hasPeriod;
            if (aHasPeriod != bHasPeriod) return aHasPeriod > bHasPeriod;
            if (a.utilization != b.utilization) return a.utilization > b.utilization;
            double aPressure = a.hasDeadline ? a.cpuExecution / static_cast<double>(a.hasDeadline ? abs(a.cpuExecution) + 1 : 1) : 0;
            double bPressure = b.hasDeadline ? b.cpuExecution / static_cast<double>(b.hasDeadline ? abs(b.cpuExecution) + 1 : 1) : 0;
            return aPressure > bPressure;
        });

    std::vector<std::vector<TaskCharacteristics>> coreTasks(coreCount);
    for (std::size_t i = 0; i < taskChars.size(); ++i) {
        std::size_t core = i % coreCount;
        coreTasks[core].push_back(taskChars[i]);
    }

    // Track whether priorities are distinct across cores
    bool hasExplicitPriorities = false;
    bool prioritiesDistinct = false;

    // Assign a policy to each core based on its task subset
    for (std::size_t core = 0; core < coreCount; ++core) {
        HybridPolicy policy = HybridPolicy::FCFS;

        if (coreTasks[core].empty()) {
            policy = HybridPolicy::FCFS;
        } else {
            bool hasPeriodicRT = false;
            bool hasRealTime = false;
            bool hasIO = false;
            long long totalCpu = 0;
            long long totalIo = 0;
            int firstPriority = 0;
            int priorityCount = 0;

            for (const auto& tc : coreTasks[core]) {
                if (tc.hasPeriod) { hasPeriodicRT = true; }
                if (tc.hasDeadline) { hasRealTime = true; }
                if (tc.ioExecution > 0) { hasIO = true; }
                totalCpu += tc.cpuExecution;
                totalIo += tc.ioExecution;

                if (tc.priority > 0) {
                    hasExplicitPriorities = true;
                    if (priorityCount == 0) {
                        firstPriority = tc.priority;
                    } else if (tc.priority != firstPriority) {
                        prioritiesDistinct = true;
                    }
                    priorityCount++;
                }
            }

            // Policy assignment logic (same as HybridSchedulerTypes)
            bool overloaded = profile_.hasUtilization && profile_.totalUtilization > 1.0;

            if (hasPeriodicRT && !overloaded) {
                if (rmAnalysis.schedulable() && rmAnalysis.status == SchedulabilityStatus::SCHEDULABLE) {
                    policy = HybridPolicy::RATE_MONOTONIC;
                } else if (edfAnalysis.schedulable() && edfAnalysis.status == SchedulabilityStatus::SCHEDULABLE) {
                    policy = HybridPolicy::EDF;
                } else if (hasRealTime && !hasPeriodicRT) {
                    policy = HybridPolicy::EDF;
                } else if (hasIO) {
                    policy = HybridPolicy::SJF;
                } else {
                    policy = HybridPolicy::FCFS;
                }
            } else if (hasRealTime && !hasPeriodicRT) {
                if (hasIO) {
                    policy = HybridPolicy::SJF;
                } else {
                    policy = HybridPolicy::EDF;
                }
            } else if (hasExplicitPriorities && prioritiesDistinct) {
                policy = HybridPolicy::PRIORITY;
            } else if (hasIO) {
                policy = HybridPolicy::SJF;
            } else if (totalCpu > totalIo * 2.0) {
                policy = HybridPolicy::FCFS;
            } else {
                policy = HybridPolicy::ROUND_ROBIN;
            }
        }

        corePolicyMap_[core] = policy;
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
    decision_.realTimeSafe = profile_.rmProven || profile_.edfProven;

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

    valid_ = (!corePolicyMap_.empty() && selectedScheduler_ != nullptr);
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