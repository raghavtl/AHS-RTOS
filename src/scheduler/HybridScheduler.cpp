#include "HybridScheduler.h"
#include "MultiCoreScheduler.h"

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
    double ioBoundRatio)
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

        selectedScheduler_ = makeHybridScheduler(decision_.selectedPolicy);
        valid_ = (selectedScheduler_ != nullptr);

        return;
    }

    auto multicore = std::make_unique<MultiCoreScheduler>(
        workload, coreCount, nullptr, cpuBoundRatio, ioBoundRatio);
    profile_ = multicore->getProfile();
    decision_ = multicore->getDecision();
    valid_ = multicore->isValid();
    selectedScheduler_ = std::move(multicore);
}

std::string HybridScheduler::name() const {
    if (!valid_) {
        return "Hybrid (invalid)";
    }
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

    return selectedScheduler_->selectNextTask(eligibleTasks);
}

const Task* HybridScheduler::selectNextTaskForCore(
    const std::vector<const Task*>& eligibleTasks,
    std::size_t coreId) const {

    if (!valid_ || !selectedScheduler_) {
        return nullptr;
    }

    // Propagate core-aware dispatch to the underlying scheduler
    // (MultiCoreScheduler overrides selectNextTaskForCore for per-core policies)
    return selectedScheduler_->selectNextTaskForCore(eligibleTasks, coreId);
}

int HybridScheduler::getQuantum() const {
    return selectedScheduler_ ? selectedScheduler_->getQuantum() : 0;
}
int HybridScheduler::quantumForCore(std::size_t core) const {
    return selectedScheduler_ ? selectedScheduler_->quantumForCore(core) : 0;
}
std::string HybridScheduler::policyNameForCore(std::size_t core) const {
    return selectedScheduler_ ? selectedScheduler_->policyNameForCore(core) : name();
}
std::optional<long long> HybridScheduler::preemptionRank(const Task& task, std::size_t core) const {
    return selectedScheduler_ ? selectedScheduler_->preemptionRank(task, core) : std::nullopt;
}
bool HybridScheduler::sharedPreemptionOrder() const {
    return selectedScheduler_ && selectedScheduler_->sharedPreemptionOrder();
}
void HybridScheduler::reset() const {
    if (selectedScheduler_) selectedScheduler_->reset();
}
void HybridScheduler::onTaskReady(const Task* task) const {
    if (selectedScheduler_) selectedScheduler_->onTaskReady(task);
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
