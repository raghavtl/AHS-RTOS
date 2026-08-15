#include "HybridScheduler.h"

#include <memory>
#include <sstream>

#include "../classification/WorkloadClassifier.h"
#include "../realtime/EDFAnalyzer.h"
#include "../realtime/RMAnalyzer.h"
#include "../realtime/SchedulabilityAnalyzer.h"

namespace ahs {

std::unique_ptr<Scheduler> makeMultiCoreScheduler(
    const Workload& workload,
    std::size_t coreCount);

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

        selectedScheduler_ = makeHybridScheduler(decision_.selectedPolicy);
        valid_ = (selectedScheduler_ != nullptr);

        return;
    }

    // Multi-core mode (coreCount > 1): Phase 13
    if (coreCount > 1) {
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

        profile_ = buildWorkloadProfile(classification, edfAnalysis, rmAnalysis, workload, coreCount);
        decision_ = makeHybridDecision(profile_);

        selectedScheduler_ = makeMultiCoreScheduler(workload, coreCount);

        valid_ = (selectedScheduler_ != nullptr);

        if (!valid_ || !selectedScheduler_) {
            // Fall back to single-core behavior
            WorkloadClassifier classifier2(cpuBoundRatio, ioBoundRatio);
            const auto classification2 = classifier2.classify(workload);

            if (classification2.valid) {
                SchedulabilityAnalyzer schedulability;
                const auto edfAnalysis = schedulability.analyze(workload, RealtimePolicy::EDF);
                const auto rmAnalysis = schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC);

                profile_ = buildWorkloadProfile(classification2, edfAnalysis, rmAnalysis, workload, 1);
                decision_ = makeHybridDecision(profile_);
                selectedScheduler_ = makeHybridScheduler(decision_.selectedPolicy);
                valid_ = (selectedScheduler_ != nullptr);
            }
        }

        return;
    }

    // Should not reach here
    decision_.selectedPolicy = HybridPolicy::NONE;
    decision_.reason = "unexpected core count";
    valid_ = false;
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
          << hybridPolicyName(decision_.selectedPolicy) << "]";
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