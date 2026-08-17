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
 * Maps the external scheduler identifier onto the existing Phase 1-18
 * scheduler implementations plus the engine configuration that drives
 * them (per-core scheduling, Phase 15 adaptive balancing, Phase 16 global
 * scheduling). No scheduler algorithm lives in this layer; every returned
 * scheduler is an existing engine implementation.
 */
enum class SchedulerId {
    LOWEST_ID,
    FCFS,
    SJF,
    PRIORITY,
    ROUND_ROBIN,
    ROUND_ROBIN_4,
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

// Parses a scheduler identifier; nullopt for anything unsupported. The
// supported names are exactly the existing engine/CLI scheduler set.
[[nodiscard]] std::optional<SchedulerId> parseSchedulerId(
    const std::string& name);

// Canonical name of a scheduler id (the request string that parsed to it).
[[nodiscard]] std::string schedulerIdName(SchedulerId id);

// True for the hybrid-decision-based modes (hybrid, phase13..phase15).
[[nodiscard]] bool isHybridBased(SchedulerId id);

/*
 * Fully resolved execution plan for one experiment.
 *
 * `scheduler` is the engine scheduler to hand to the ExecutionEngine.
 * When it is null the engine must not run; the reason is in `skipReason`
 * (adaptive/hybrid decision NONE, invalid decision, nothing to schedule).
 */
struct SchedulerPlan {
    SchedulerId id = SchedulerId::LOWEST_ID;
    std::string requestedName;
    std::size_t coreCount = 1;
    int quantum = 0;              // engine quantum of the resolved scheduler
    bool adaptiveBalancing = false;
    bool globalScheduling = false;
    bool hybridBased = false;

    std::unique_ptr<Scheduler> scheduler;

    // Resolved decision information for the experiment result.
    std::optional<WorkloadClassification> classification;
    std::optional<SchedulingRecommendation> recommendation;
    std::optional<HybridDecision> hybridDecision;
    std::optional<WorkloadProfile> hybridProfile;
    std::string hybridError;      // invalid hybrid decision reason
    std::string skipReason;       // when scheduler is null
};

class SchedulerAdapter {
public:
    // Ordered list of every supported scheduler identifier.
    [[nodiscard]] static std::vector<std::string> supportedSchedulers();

    /*
     * Build the engine-ready plan for a validated request. The workload is
     * only inspected (never modified). Deterministic: the same workload and
     * request always produce the same plan.
     */
    [[nodiscard]] SchedulerPlan build(const Workload& workload,
                                      const ExperimentRequest& request) const;
};

} // namespace app
} // namespace ahs