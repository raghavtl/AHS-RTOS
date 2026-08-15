#include "HybridScheduler.h"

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
    double ioBoundRatio) {

    if (workload.taskCount() == 0) {
        decision_.selectedPolicy = HybridPolicy::NONE;
        decision_.reason = "empty workload: no tasks to schedule";
        valid_ = false;
        return;
    }

    // Classify the workload
    WorkloadClassifier classifier(cpuBoundRatio, ioBoundRatio);
    const auto classification = classifier.classify(workload);

    if (!classification.valid) {
        decision_.selectedPolicy = HybridPolicy::NONE;
        decision_.reason = "invalid workload: " + classification.reason;
        valid_ = false;
        return;
    }

    // Run schedulability analysis
    SchedulabilityAnalyzer schedulability;
    const auto edfAnalysis = schedulability.analyze(workload, RealtimePolicy::EDF);
    const auto rmAnalysis = schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC);

    // Build profile and make decision
    profile_ = buildWorkloadProfile(classification, edfAnalysis, rmAnalysis, workload, coreCount);
    decision_ = makeHybridDecision(profile_);

    // Create the selected scheduler
    selectedScheduler_ = makeHybridScheduler(decision_.selectedPolicy);
    valid_ = (selectedScheduler_ != nullptr);
}

std::string HybridScheduler::name() const {
    if (!valid_) {
        return "Hybrid (invalid)";
    }
    return std::string("Hybrid [") + hybridPolicyName(decision_.selectedPolicy) + "]";
}

const Task* HybridScheduler::selectNextTask(
    const std::vector<const Task*>& eligibleTasks) const {

    if (!valid_ || !selectedScheduler_) {
        return nullptr;
    }
    return selectedScheduler_->selectNextTask(eligibleTasks);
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

} // namespace ahs