#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../../adaptive/AdaptiveScheduler.h"
#include "../../classification/WorkloadClassification.h"
#include "../../scheduler/Scheduler.h"
#include "../../scheduler/HybridSchedulerTypes.h"
#include "../../workload/Workload.h"
#include "../ExperimentRequest.h"

namespace ahs {
namespace app {

/*
 * Phase 19 scheduler selection boundary.
 *
 * Maps external scheduler identifiers onto existing engine implementations
 * and configuration options (per-core scheduling, Phase 15 adaptive balancing,
 * Phase 16/17 global scheduling). No scheduler algorithm lives in this layer.
 */
enum class SchedulerId {
    LOWEST_ID,
    FCFS,
    SJF,
    PRIORITY,
    ROUND_ROBIN,
    ROUND_ROBIN_4,
    DYNAMIC_ROUND_ROBIN,
    EDF,
    RATE_MONOTONIC,
    ADAPTIVE,
    HYBRID,
    PHASE13,
    PHASE14,
    PHASE15,
    PHASE16,
    PHASE17,
};

// Parses a scheduler identifier; nullopt for unsupported names.
[[nodiscard]] std::optional<SchedulerId> parseSchedulerId(
    const std::string& name);

// Canonical name of a scheduler id.
[[nodiscard]] std::string schedulerIdName(SchedulerId id);

// True for hybrid-decision-based modes (hybrid, phase13..phase15).
[[nodiscard]] bool isHybridBased(SchedulerId id);

/*
 * Fully resolved execution plan for one experiment.
 */
struct SchedulerPlan {
    SchedulerId id = SchedulerId::LOWEST_ID;
    std::string requestedName;
    std::size_t coreCount = 1;
    int quantum = 0;
    bool adaptiveBalancing = false;
    bool globalScheduling = false;
    bool hybridBased = false;

    std::unique_ptr<Scheduler> scheduler;

    std::optional<WorkloadClassification> classification;
    std::optional<SchedulingRecommendation> recommendation;
    std::optional<HybridDecision> hybridDecision;
    std::optional<WorkloadProfile> hybridProfile;
    std::string hybridError;
    std::string skipReason;
};

class SchedulerAdapter {
public:
    // Ordered list of every supported scheduler identifier.
    [[nodiscard]] static std::vector<std::string> supportedSchedulers();

    // Builds the engine-ready plan for a validated request.
    [[nodiscard]] SchedulerPlan build(const Workload& workload,
                                      const ExperimentRequest& request) const;
};

} // namespace app
} // namespace ahs
