#include "SchedulerAdapter.h"

#include <algorithm>
#include <utility>

#include "../SchedulerNames.h"
#include "../../realtime/SchedulabilityAnalyzer.h"
#include "../../scheduler/HybridScheduler.h"
#include "../../scheduler/EDFScheduler.h"
#include "../../scheduler/FCFSScheduler.h"
#include "../../scheduler/RMScheduler.h"
#include "../../scheduler/SJFScheduler.h"
#include "../../scheduler/PriorityScheduler.h"
#include "../../scheduler/RoundRobinScheduler.h"
#include "../../classification/WorkloadClassifier.h"

namespace ahs {
namespace app {

namespace {

constexpr int kDefaultRoundRobinQuantum = 2;
constexpr int kRoundRobin4Quantum = 4;

} // namespace

std::optional<SchedulerId> parseSchedulerId(const std::string& name) {
    if (name == "lowestid") return SchedulerId::LOWEST_ID;
    if (name == "fcfs") return SchedulerId::FCFS;
    if (name == "sjf") return SchedulerId::SJF;
    if (name == "priority") return SchedulerId::PRIORITY;
    if (name == "rr") return SchedulerId::ROUND_ROBIN;
    if (name == "rr4") return SchedulerId::ROUND_ROBIN_4;
    if (name == "dqrr") return SchedulerId::DYNAMIC_ROUND_ROBIN;
    if (name == "edf") return SchedulerId::EDF;
    if (name == "rm") return SchedulerId::RATE_MONOTONIC;
    if (name == "adaptive") return SchedulerId::ADAPTIVE;
    if (name == "hybrid") return SchedulerId::HYBRID;
    if (name == "phase13") return SchedulerId::PHASE13;
    if (name == "phase14") return SchedulerId::PHASE14;
    if (name == "phase15" || name == "balanced-hybrid") return SchedulerId::PHASE15;
    if (name == "phase16") return SchedulerId::PHASE16;
    if (name == "phase17") return SchedulerId::PHASE17;
    // Public spelling of the global EDF scheduler mapped to canonical engine ID
    if (name == "gedf" || name == "g-edf" || name == "global-edf") {
        return SchedulerId::PHASE17;
    }
    return std::nullopt;
}

std::string schedulerIdName(SchedulerId id) {
    switch (id) {
        case SchedulerId::LOWEST_ID: return "lowestid";
        case SchedulerId::FCFS: return "fcfs";
        case SchedulerId::SJF: return "sjf";
        case SchedulerId::PRIORITY: return "priority";
        case SchedulerId::ROUND_ROBIN: return "rr";
        case SchedulerId::ROUND_ROBIN_4: return "rr4";
        case SchedulerId::DYNAMIC_ROUND_ROBIN: return "dqrr";
        case SchedulerId::EDF: return "edf";
        case SchedulerId::RATE_MONOTONIC: return "rm";
        case SchedulerId::ADAPTIVE: return "adaptive";
        case SchedulerId::HYBRID: return "hybrid";
        case SchedulerId::PHASE13: return "phase13";
        case SchedulerId::PHASE14: return "phase14";
        case SchedulerId::PHASE15: return "phase15";
        case SchedulerId::PHASE16: return "phase16";
        case SchedulerId::PHASE17: return "phase17";
    }
    return "unknown";
}

bool isHybridBased(SchedulerId id) {
    return id == SchedulerId::HYBRID || id == SchedulerId::PHASE13 ||
           id == SchedulerId::PHASE14 || id == SchedulerId::PHASE15;
}

std::vector<std::string> SchedulerAdapter::supportedSchedulers() {
    std::vector<std::string> identifiers;
    for (const SchedulerDescriptor& entry : publicSchedulers()) {
        identifiers.push_back(entry.id);
    }
    // Compatibility-only engine modes. They remain directly accepted for
    // existing clients and core/CLI workflows, but are never in the public
    // catalog or web/terminal selection surfaces.
    for (const char* compatibility :
         {"lowestid", "adaptive", "hybrid", "balanced-hybrid", "dqrr", "gedf", "g-edf",
          "global-edf", "phase16", "phase17"}) {
        identifiers.push_back(compatibility);
    }
    for (const char* alias : {"g-edf", "global-edf", "phase13", "phase14",
                              "phase15", "phase16", "phase17"}) {
        identifiers.push_back(alias);
    }
    return identifiers;
}

SchedulerPlan SchedulerAdapter::build(const Workload& workload,
                                      const ExperimentRequest& request) const {
    SchedulerPlan plan;
    plan.coreCount = request.coreCount < 1 ? 1 : request.coreCount;
    plan.requestedName = request.scheduler;
    const auto parsed = parseSchedulerId(request.scheduler);
    if (!parsed.has_value()) {
        plan.skipReason = "unknown scheduler";
        return plan;
    }
    plan.id = *parsed;
    plan.hybridBased = isHybridBased(plan.id);

    switch (plan.id) {
        case SchedulerId::LOWEST_ID:
            plan.scheduler = std::make_unique<LowestTaskIdScheduler>();
            break;
        case SchedulerId::FCFS:
            plan.scheduler = std::make_unique<FCFSScheduler>();
            break;
        case SchedulerId::SJF:
            plan.scheduler = std::make_unique<SJFScheduler>();
            break;
        case SchedulerId::PRIORITY:
            plan.scheduler = std::make_unique<PriorityScheduler>();
            break;
        case SchedulerId::ROUND_ROBIN: {
            const int quantum =
                request.roundRobinQuantum.value_or(kDefaultRoundRobinQuantum);
            plan.scheduler = std::make_unique<RoundRobinScheduler>(quantum);
            break;
        }
        case SchedulerId::ROUND_ROBIN_4:
            plan.scheduler = std::make_unique<RoundRobinScheduler>(
                kRoundRobin4Quantum);
            break;
        case SchedulerId::DYNAMIC_ROUND_ROBIN:
            plan.scheduler = std::make_unique<RoundRobinScheduler>(0, true);
            break;
        case SchedulerId::EDF:
            plan.scheduler = std::make_unique<EDFScheduler>();
            break;
        case SchedulerId::RATE_MONOTONIC:
            plan.scheduler = std::make_unique<RMScheduler>();
            break;
        case SchedulerId::ADAPTIVE: {
            const WorkloadClassifier classifier;
            plan.classification = classifier.classify(workload, plan.coreCount);
            if (!plan.classification->valid) {
                plan.skipReason = "workload classification failed";
                return plan;
            }
            const SchedulabilityAnalyzer schedulability;
            const AnalysisResult edfResult =
                schedulability.analyze(workload, RealtimePolicy::EDF);
            const AnalysisResult rmResult =
                schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC);
            const AdaptiveScheduler adaptive;
            plan.recommendation =
                adaptive.recommend(*plan.classification, edfResult, rmResult);
            if (plan.recommendation->scheduler == RecommendedScheduler::NONE) {
                plan.skipReason = "no tasks to schedule";
                return plan;
            }
            plan.scheduler = makeScheduler(plan.recommendation->scheduler);
            break;
        }
        case SchedulerId::HYBRID:
        case SchedulerId::PHASE13:
        case SchedulerId::PHASE14:
        case SchedulerId::PHASE15: {
            auto hybrid =
                std::make_unique<HybridScheduler>(workload, plan.coreCount,
                    kCpuBoundRatio, kIoBoundRatio, plan.id == SchedulerId::HYBRID);
            if (!hybrid->isValid()) {
                plan.hybridError = hybrid->getDecision().reason;
                plan.skipReason = "hybrid decision invalid";
                return plan;
            }
            plan.hybridDecision = hybrid->getDecision();
            plan.hybridProfile = hybrid->getProfile();
            if (plan.hybridDecision->selectedPolicy == HybridPolicy::NONE) {
                plan.skipReason = "hybrid selected no execution policy";
                return plan;
            }
            plan.scheduler = std::move(hybrid);
            plan.adaptiveBalancing = (plan.id == SchedulerId::PHASE15);
            break;
        }
        case SchedulerId::PHASE16:
        case SchedulerId::PHASE17:
            plan.scheduler = std::make_unique<EDFScheduler>();
            plan.globalScheduling = true;
            break;
    }

    if (plan.scheduler) {
        plan.quantum = plan.scheduler->getQuantum();
    }
    return plan;
}

} // namespace app
} // namespace ahs
