#include "AdaptiveScheduler.h"

#include <string>

#include "../scheduler/EDFScheduler.h"
#include "../scheduler/FCFSScheduler.h"
#include "../scheduler/PriorityScheduler.h"
#include "../scheduler/RMScheduler.h"
#include "../scheduler/RoundRobinScheduler.h"
#include "../scheduler/SJFScheduler.h"

namespace ahs {

std::string SchedulingRecommendation::schedulerName() const {
    switch (scheduler) {
        case RecommendedScheduler::FCFS: return "FCFS";
        case RecommendedScheduler::SJF: return "SJF";
        case RecommendedScheduler::PRIORITY: return "Priority";
        case RecommendedScheduler::ROUND_ROBIN: return "Round Robin";
        case RecommendedScheduler::EDF: return "EDF";
        case RecommendedScheduler::RATE_MONOTONIC: return "RM";
        case RecommendedScheduler::NONE: return "None";
    }
    return "Unknown";
}

std::string SchedulingRecommendation::schedulerKey() const {
    switch (scheduler) {
        case RecommendedScheduler::FCFS: return "fcfs";
        case RecommendedScheduler::SJF: return "sjf";
        case RecommendedScheduler::PRIORITY: return "priority";
        case RecommendedScheduler::ROUND_ROBIN: return "rr";
        case RecommendedScheduler::EDF: return "edf";
        case RecommendedScheduler::RATE_MONOTONIC: return "rm";
        case RecommendedScheduler::NONE: return "none";
    }
    return "unknown";
}

SchedulingRecommendation AdaptiveScheduler::recommend(
    const WorkloadClassification& classification,
    const AnalysisResult& edfAnalysis,
    const AnalysisResult& rmAnalysis) const {

    SchedulingRecommendation recommendation;

    if (!classification.valid) {
        recommendation.scheduler = RecommendedScheduler::NONE;
        recommendation.reason =
            "cannot recommend a scheduler for an invalid workload";
        return recommendation;
    }

    if (classification.taskCount == 0) {
        recommendation.scheduler = RecommendedScheduler::NONE;
        recommendation.reason = "no tasks to schedule: the workload is empty";
        return recommendation;
    }

    if (classification.realTimePresent) {
        const std::string multicoreNote = classification.coreCount > 1
            ? ". The stated analysis applies to one core; multicore execution is evaluated separately."
            : "";
        // RM is proven schedulable by a conservative utilization bound; it is
        // preferred over EDF when both are proven because fixed-priority
        // scheduling is deterministic and has minimal overhead.
        if (rmAnalysis.schedulable()) {
            recommendation.scheduler = RecommendedScheduler::RATE_MONOTONIC;
            recommendation.realTimeSafe = classification.totalIoExecution == 0;
            recommendation.reason =
                "Rate Monotonic is proven schedulable for this implicit-deadline "
                "periodic workload by the RM utilization bound; fixed-priority "
                "scheduling is deterministic and has minimal overhead";
            if (!recommendation.realTimeSafe)
                recommendation.reason += ". The CPU-only bound does not cover this workload's I/O.";
            recommendation.realTimeSafe = recommendation.realTimeSafe && multicoreNote.empty();
            recommendation.reason += multicoreNote;
            return recommendation;
        }

        // EDF has an exact (sufficient and necessary) test for implicit
        // deadlines, so it is chosen whenever RM could not prove the workload.
        if (edfAnalysis.schedulable()) {
            recommendation.scheduler = RecommendedScheduler::EDF;
            recommendation.realTimeSafe = classification.totalIoExecution == 0;
            recommendation.reason =
                "EDF is proven schedulable for this implicit-deadline periodic "
                "workload by the exact EDF test (U <= 1); the RM utilization "
                "bound is not satisfied";
            if (!recommendation.realTimeSafe)
                recommendation.reason += ". The CPU-only bound does not cover this workload's I/O.";
            recommendation.realTimeSafe = recommendation.realTimeSafe && multicoreNote.empty();
            recommendation.reason += multicoreNote;
            return recommendation;
        }

        // No real-time policy could be proven. Report the situation clearly
        // instead of claiming safety.
        recommendation.scheduler = RecommendedScheduler::EDF;
        recommendation.realTimeSafe = false;
        if (edfAnalysis.status == SchedulabilityStatus::NOT_SCHEDULABLE ||
            rmAnalysis.status == SchedulabilityStatus::NOT_SCHEDULABLE) {
            recommendation.reason =
                "deadline-sensitive workload that is NOT schedulable on a "
                "single CPU (utilization exceeds capacity); EDF is the closest "
                "real-time fit but no deadline guarantee is provided";
        } else {
            recommendation.reason =
                "deadline-sensitive workload whose schedulability is "
                "inconclusive under both EDF and RM; EDF is recommended as it "
                "provides the strongest sufficient test, but no deadline "
                "guarantee is provided";
        }
        recommendation.reason += multicoreNote;
        return recommendation;
    }

    // Non-real-time workloads carry no deadlines, so there is nothing to
    // guarantee. The compute-mix heuristics below are selection policies, not
    // optimality claims.
    recommendation.realTimeSafe = true;

    if (classification.hasExplicitPriorities &&
        classification.prioritiesDistinct) {
        recommendation.scheduler = RecommendedScheduler::PRIORITY;
        recommendation.reason =
            "tasks carry explicit, distinct priorities; the Priority scheduler "
            "preserves the stated priority semantics";
        return recommendation;
    }

    switch (classification.computeMix) {
        case ComputeMix::CPU_BOUND:
            recommendation.scheduler = RecommendedScheduler::FCFS;
            recommendation.reason =
                "CPU-bound workload: First-Come, First-Served minimizes "
                "scheduling overhead for tasks that run to completion";
            return recommendation;
        case ComputeMix::IO_BOUND:
            recommendation.scheduler = RecommendedScheduler::SJF;
            recommendation.reason =
                "I/O-bound workload: Shortest Job First favors the short CPU "
                "bursts typical of I/O-bound tasks, reducing average wait time";
            return recommendation;
        case ComputeMix::MIXED:
            recommendation.scheduler = RecommendedScheduler::ROUND_ROBIN;
            recommendation.reason =
                "mixed CPU/I/O workload: Round Robin provides fair progress "
                "across heterogeneous task types and prevents starvation";
            return recommendation;
        case ComputeMix::NONE:
        default:
            recommendation.scheduler = RecommendedScheduler::FCFS;
            recommendation.reason =
                "general workload with no distinguishing compute or real-time "
                "characteristics; First-Come, First-Served is the simplest "
                "safe choice";
            return recommendation;
    }
}

std::unique_ptr<Scheduler> makeScheduler(RecommendedScheduler scheduler) {
    switch (scheduler) {
        case RecommendedScheduler::FCFS:
            return std::make_unique<FCFSScheduler>();
        case RecommendedScheduler::SJF:
            return std::make_unique<SJFScheduler>();
        case RecommendedScheduler::PRIORITY:
            return std::make_unique<PriorityScheduler>();
        case RecommendedScheduler::ROUND_ROBIN:
            return std::make_unique<RoundRobinScheduler>(2);
        case RecommendedScheduler::EDF:
            return std::make_unique<EDFScheduler>();
        case RecommendedScheduler::RATE_MONOTONIC:
            return std::make_unique<RMScheduler>();
        case RecommendedScheduler::NONE:
            break;
    }
    return nullptr;
}

} // namespace ahs
