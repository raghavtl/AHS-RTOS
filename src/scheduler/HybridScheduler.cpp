#include "HybridScheduler.h"
#include "MultiCoreScheduler.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <sstream>

#include "../classification/WorkloadClassifier.h"
#include "../realtime/EDFAnalyzer.h"
#include "../realtime/RMAnalyzer.h"
#include "../realtime/SchedulabilityAnalyzer.h"

namespace ahs {

HybridScheduler::HybridScheduler(
    const Workload& workload,
    std::size_t coreCount,
    double cpuBoundRatio,
    double ioBoundRatio,
    bool runtimeAdaptive)
    : runtimeAdaptive_(runtimeAdaptive), dispatchPolicies_(coreCount, nullptr)
{
    if (coreCount == 0) {
        decision_.selectedPolicy = HybridPolicy::NONE;
        decision_.reason = "invalid core count: must be >= 1";
        valid_ = false;
        return;
    }

    if (workload.taskCount() == 0) {
        decision_.selectedPolicy = HybridPolicy::NONE;
        decision_.reason = "empty workload: no tasks to schedule";
        valid_ = false;
        return;
    }

    // Single-core mode (coreCount == 1): original Phase 12 behavior
    if (coreCount == 1) {
        WorkloadClassifier classifier(cpuBoundRatio, ioBoundRatio);
        const auto classification = classifier.classify(workload);

        if (!classification.valid) {
            decision_.selectedPolicy = HybridPolicy::NONE;
            decision_.reason = "invalid workload: " + classification.reason;
            valid_ = false;
            return;
        }

        SchedulabilityAnalyzer schedulability;
        const auto edfAnalysis = schedulability.analyze(workload, RealtimePolicy::EDF);
        const auto rmAnalysis = schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC);

        profile_ = buildWorkloadProfile(classification, edfAnalysis, rmAnalysis, workload, 1);
        decision_ = makeHybridDecision(profile_);
        if (profile_.realTimePresent && profile_.totalIoExecution > 0 && decision_.realTimeSafe) {
            decision_.realTimeSafe = false;
            decision_.reason += ". The CPU-only bound does not cover this workload's I/O.";
        }

        if (runtimeAdaptive_) decision_.realTimeSafe = false;
        selectedScheduler_ = makeHybridScheduler(decision_.selectedPolicy);
        valid_ = (selectedScheduler_ != nullptr);

        return;
    }

    auto multicore = std::make_unique<MultiCoreScheduler>(
        workload, coreCount, nullptr, cpuBoundRatio, ioBoundRatio);
    profile_ = multicore->getProfile();
    decision_ = multicore->getDecision();
    if (runtimeAdaptive_) decision_.realTimeSafe = false;
    valid_ = multicore->isValid();
    selectedScheduler_ = std::move(multicore);
}

std::string HybridScheduler::name() const {
    if (!valid_) {
        return "Hybrid (invalid)";
    }
    if (runtimeAdaptive_) return "Hybrid (adaptive dispatch)";
    if (profile_.coreCount <= 1) {
        return std::string("Hybrid [") + hybridPolicyName(decision_.selectedPolicy) + "]";
    } else {
        std::ostringstream n;
        n << "Hybrid-MC [" << profile_.coreCount << " cores, "
          << "per-core policies]";
        return n.str();
    }
}

const Task* HybridScheduler::selectNextTask(
    const std::vector<const Task*>& eligibleTasks) const {

    if (!valid_ || !selectedScheduler_) {
        return nullptr;
    }

    return selectNextTaskForCore(eligibleTasks, 0);
}

const Task* HybridScheduler::selectNextTaskForCore(
    const std::vector<const Task*>& eligibleTasks,
    std::size_t coreId) const {

    if (!valid_ || !selectedScheduler_) {
        return nullptr;
    }

    if (!runtimeAdaptive_ || coreId >= dispatchPolicies_.size()) {
        return selectedScheduler_->selectNextTaskForCore(eligibleTasks, coreId);
    }

    std::vector<const Task*> hard;
    bool hasDeadline = false;
    long long cpu = 0;
    long long io = 0;
    for (const Task* task : eligibleTasks) {
        if (!task || task->getState() != TaskState::READY) continue;
        hasDeadline = hasDeadline || task->getDeadline() > 0;
        if (task->getCriticality() == TaskCriticality::HARD) hard.push_back(task);
        for (const auto& phase : task->getPhases()) {
            (phase.type == PhaseType::CPU ? cpu : io) += phase.remaining;
        }
    }

    // Preserve the scheduler's current workload policy for a mixed ready
    // set. Homogeneous READY work can dispatch using its own objective.
    const Scheduler* policy = selectedScheduler_.get();
    if (hasDeadline) policy = &runtimeEdf_;
    else if (io > 0 && cpu <= io / 2) policy = &runtimeRr_;
    else if (cpu > 0 && io <= cpu / 2 && !profile_.prioritiesDistinct) policy = &runtimeSjf_;

    dispatchPolicies_[coreId] = policy;
    return policy->selectNextTaskForCore(hard.empty() ? eligibleTasks : hard, coreId);
}

int HybridScheduler::getQuantum() const {
    return selectedScheduler_ ? selectedScheduler_->getQuantum() : 0;
}
int HybridScheduler::quantumForCore(std::size_t core) const {
    return selectedScheduler_ ? selectedScheduler_->quantumForCore(core) : 0;
}
int HybridScheduler::dispatchQuantum(std::size_t core, const std::vector<const Task*>& eligible) const {
    if (runtimeAdaptive_ && core < dispatchPolicies_.size() && dispatchPolicies_[core]) {
        return dispatchPolicies_[core]->dispatchQuantum(core, eligible);
    }
    return selectedScheduler_ ? selectedScheduler_->dispatchQuantum(core, eligible) : 0;
}
std::string HybridScheduler::policyNameForCore(std::size_t core) const {
    if (runtimeAdaptive_) return "Adaptive dispatch";
    return selectedScheduler_ ? selectedScheduler_->policyNameForCore(core) : name();
}
std::string HybridScheduler::activeDispatchPolicy(std::size_t core) const {
    if (!runtimeAdaptive_ || core >= dispatchPolicies_.size() || !dispatchPolicies_[core]) return {};
    return dispatchPolicies_[core]->policyNameForCore(core);
}
std::optional<long long> HybridScheduler::preemptionRank(const Task& task, std::size_t core) const {
    if (runtimeAdaptive_) {
        if (task.getDeadline() <= 0) return std::numeric_limits<long long>::max();
        constexpr long long nonHardOffset = 1LL << 33; // exceeds every allowed absolute deadline
        return absoluteDeadline(task) +
            (task.getCriticality() == TaskCriticality::HARD ? 0 : nonHardOffset);
    }
    return selectedScheduler_ ? selectedScheduler_->preemptionRank(task, core) : std::nullopt;
}
bool HybridScheduler::sharedPreemptionOrder() const {
    return runtimeAdaptive_ || (selectedScheduler_ && selectedScheduler_->sharedPreemptionOrder());
}
void HybridScheduler::reset() const {
    if (selectedScheduler_) selectedScheduler_->reset();
    runtimeRr_.reset();
    std::fill(dispatchPolicies_.begin(), dispatchPolicies_.end(), nullptr);
}
void HybridScheduler::onTaskReady(const Task* task) const {
    if (selectedScheduler_) selectedScheduler_->onTaskReady(task);
    if (runtimeAdaptive_) runtimeRr_.onTaskReady(task);
}

const HybridDecision& HybridScheduler::getDecision() const {
    return decision_;
}

const WorkloadProfile& HybridScheduler::getProfile() const {
    return profile_;
}

bool HybridScheduler::isValid() const {
    return valid_;
}

std::size_t HybridScheduler::effectiveCoreCount() const {
    return profile_.coreCount;
}

// ============================================================================
// Factory: create a HybridScheduler for the given workload and core count.
// ============================================================================

std::unique_ptr<Scheduler> makeHybridScheduler(
    const Workload& workload,
    std::size_t coreCount) {

    return std::make_unique<HybridScheduler>(workload, coreCount);
}

} // namespace ahs
