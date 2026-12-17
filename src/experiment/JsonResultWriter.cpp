#include "JsonResultWriter.h"

#include "../classification/WorkloadClassifier.h"
#include "../core/Task.h"
#include "../realtime/DeadlineAnalyzer.h"
#include "../realtime/UtilizationAnalyzer.h"

#include <algorithm>
#include <map>
#include <ostream>
#include <set>
#include <vector>

namespace ahs {
namespace experiment {

namespace {

// Amount of CPU work of the task (sum of CPU phase durations).
long long cpuDemand(const Task& task) {
    long long total = 0;
    for (const Phase& phase : task.getPhases()) {
        if (phase.type == PhaseType::CPU) {
            total += phase.duration;
        }
    }
    return total;
}

// Amount of I/O work of the task (sum of I/O phase durations).
long long ioDemand(const Task& task) {
    long long total = 0;
    for (const Phase& phase : task.getPhases()) {
        if (phase.type == PhaseType::IO) {
            total += phase.duration;
        }
    }
    return total;
}

// Writes `value` as a quoted, escaped JSON string.
void jsonString(std::ostream& out, const std::string& value) {
    static const char kHex[] = "0123456789abcdef";
    out << '"';
    for (const char c : value) {
        switch (c) {
            case '"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    out << "\\u00" << kHex[(c >> 4) & 0x0F]
                        << kHex[c & 0x0F];
                } else {
                    out << c;
                }
        }
    }
    out << '"';
}

// Default stream formatting is deterministic and matches the human CLI.
void jsonNumber(std::ostream& out, double value) { out << value; }

// Human-readable name of a schedulability status.
const char* statusName(SchedulabilityStatus status) {
    switch (status) {
        case SchedulabilityStatus::SCHEDULABLE: return "SCHEDULABLE";
        case SchedulabilityStatus::NOT_PROVEN: return "NOT_PROVEN";
        case SchedulabilityStatus::NOT_SCHEDULABLE: return "NOT_SCHEDULABLE";
        case SchedulabilityStatus::INVALID_INPUT: return "INVALID_INPUT";
    }
    return "UNKNOWN";
}

// Serializes one AnalysisResult as a JSON object.
void writeAnalysisResult(std::ostream& out, const AnalysisResult& result) {
    out << "{";
    out << "\"valid\":" << (result.valid ? "true" : "false") << ",";
    out << "\"status\":";
    jsonString(out, statusName(result.status));
    out << ",";
    out << "\"utilization\":";
    jsonNumber(out, result.utilization);
    out << ",";
    out << "\"bound\":";
    jsonNumber(out, result.bound);
    out << ",";
    out << "\"reason\":";
    jsonString(out, result.reason);
    out << "}";
}

// Serializes one trace-event type name as a JSON string.
const char* eventCountName(EventType type) {
    switch (type) {
        case EventType::TASK_ARRIVED: return "ARRIVED";
        case EventType::CPU_STARTED: return "CPU";
        case EventType::CPU_COMPLETED: return "CPU_COMPLETED";
        case EventType::IO_STARTED: return "IO";
        case EventType::IO_COMPLETED: return "IO_COMPLETED";
        case EventType::TASK_COMPLETED: return "COMPLETED";
        case EventType::CPU_IDLE: return "CPU_IDLE";
        case EventType::PREEMPTED: return "PREEMPTED";
        case EventType::TASK_MIGRATED: return "MIGRATED";
        case EventType::TASK_STOLEN: return "STOLEN";
    }
    return "UNKNOWN";
}

// Per-core metrics derived from the trace and the ExecutionResult.
struct PerCoreJson {
    std::size_t coreId = 0;
    int busyTime = 0;
    int idleTime = 0;
    double utilization = 0.0;
    int distinctTasks = 0;
    int contextSwitches = 0;
    int preemptions = 0;
    int migrations = 0;
    int steals = 0;
};

} // namespace

void writeExperimentJson(std::ostream& out,
                         const Workload& workload,
                         const ExecutionResult& result,
                         const JsonExperimentData& data) {
    const std::size_t coreCount = data.run.coreCount;

    long long totalCpuDemand = 0;
    long long totalIoDemand = 0;
    for (const Task& task : workload) {
        totalCpuDemand += cpuDemand(task);
        totalIoDemand += ioDemand(task);
    }

    // Utilization of the workload under the standard analyzer (valid only
    // when every task carries real-time attributes).
    std::optional<double> workloadUtilization;
    const UtilizationResult utilization =
        UtilizationAnalyzer(kSingleCpuCapacity).analyze(workload);
    if (utilization.valid) {
        workloadUtilization = utilization.totalUtilization;
    }

    out << "{";
    out << "\"schema\":1,";
    out << "\"program\":";
    jsonString(out, "AHS-RTOS");
    out << ",";
    out << "\"mode\":";
    jsonString(out, data.run.mode);
    out << ",";
    out << "\"scheduler\":";
    jsonString(out, data.run.scheduler);
    out << ",";
    if (!data.experimentId.empty()) {
        out << "\"experiment_id\":";
        jsonString(out, data.experimentId);
        out << ",";
    }
    out << "\"quantum\":";
    out << data.run.quantum;
    out << ",";
    out << "\"core_count\":";
    out << coreCount;
    out << ",";
    out << "\"workload_source\":";
    jsonString(out, data.workloadSource);
    out << ",";

    // ------------------------------------------------------------------
    // Workload
    // ------------------------------------------------------------------
    out << "\"workload\":{";
    out << "\"task_count\":" << workload.taskCount() << ",";
    out << "\"cpu_demand\":" << totalCpuDemand << ",";
    out << "\"io_demand\":" << totalIoDemand << ",";
    out << "\"cpu_io_ratio\":";
    if (totalIoDemand == 0) {
        out << "null";
    } else {
        jsonNumber(out, static_cast<double>(totalCpuDemand) /
                            static_cast<double>(totalIoDemand));
    }
    out << ",";
    out << "\"utilization\":";
    if (workloadUtilization.has_value()) {
        jsonNumber(out, *workloadUtilization);
    } else {
        out << "null";
    }
    out << ",";
    const auto c = data.classification && data.classification->coreCount == coreCount
        ? *data.classification : WorkloadClassifier{}.classify(workload, coreCount);
    {
        out << "\"classification\":{";
        out << "\"valid\":" << (c.valid ? "true" : "false");
        out << ",\"type\":";
        jsonString(out, workloadTypeName(c.type));
        out << ",\"compute_mix\":";
        jsonString(out, computeMixName(c.computeMix));
        out << ",\"selection_objective\":";
        jsonString(out, selectionObjectiveName(c.computeMix));
        out << ",\"cores\":" << c.coreCount
            << ",\"task_count\":" << c.taskCount
            << ",\"cpu_ticks\":" << c.totalCpuExecution
            << ",\"io_ticks\":" << c.totalIoExecution
            << ",\"cpu_bursts\":" << c.totalCpuPhaseCount
            << ",\"io_bursts\":" << c.totalIoPhaseCount
            << ",\"release_times\":" << c.releaseTimes
            << ",\"first_arrival\":" << c.firstArrival
            << ",\"last_arrival\":" << c.lastArrival
            << ",\"deadlines\":" << c.deadlineCount
            << ",\"periodic\":" << c.periodicCount
            << ",\"periodic_deadlines\":" << c.periodicDeadlineCount
            << ",\"soft_real_time\":" << c.softRealTimeCount
            << ",\"hard_real_time\":" << c.hardRealTimeCount
            << ",\"varied_priorities\":" << (c.prioritiesDistinct ? "true" : "false")
            << ",\"cpu_io_ratio\":";
        if (c.cpuIoRatio) jsonNumber(out, *c.cpuIoRatio);
        else out << "null";
        out << ",\"periodic_cpu_demand\":";
        if (c.hasUtilization) jsonNumber(out, c.totalUtilization);
        else out << "null";
        out << ",\"tasks\":[";
        bool first = true;
        for (const auto& task : c.tasks) {
            if (!first) out << ",";
            first = false;
            out << "{\"task_id\":" << task.taskId << ",\"compute_mix\":";
            jsonString(out, computeMixName(task.computeMix));
            out << ",\"deadline_class\":";
            jsonString(out, deadlineClassName(task.deadlineClass));
            out << "}";
        }
        out << "]},";
    }
    out << "\"tasks\":[";
    for (std::size_t i = 0; i < workload.taskCount(); ++i) {
        const Task& task = workload[i];
        if (i > 0) {
            out << ",";
        }
        out << "{";
        out << "\"id\":" << task.getId() << ",";
        out << "\"arrival\":" << task.getArrivalTime() << ",";
        out << "\"priority\":" << task.getPriority() << ",";
        out << "\"deadline\":" << task.getDeadline() << ",";
        out << "\"period\":" << task.getPeriod() << ",";
        out << "\"wcet\":" << task.getWcet() << ",";
        if (task.getCriticality() != TaskCriticality::UNSPECIFIED) {
            out << "\"criticality\":";
            jsonString(out, taskCriticalityName(task.getCriticality()));
            out << ",";
        }
        out << "\"cpu_demand\":" << cpuDemand(task) << ",";
        out << "\"io_demand\":" << ioDemand(task) << ",";
        out << "\"phases\":[";
        const std::vector<Phase>& phases = task.getPhases();
        for (std::size_t p = 0; p < phases.size(); ++p) {
            if (p > 0) {
                out << ",";
            }
            out << "{";
            out << "\"type\":";
            jsonString(out, phases[p].type == PhaseType::CPU ? "CPU" : "IO");
            out << ",\"duration\":" << phases[p].duration;
            out << "}";
        }
        out << "]";
        out << "}";
    }
    out << "]";
    out << "},";

    // ------------------------------------------------------------------
    // Hybrid decision (hybrid / multicore / phase13..15)
    // ------------------------------------------------------------------
    if (data.hybridValid || !data.hybridError.empty()) {
        out << "\"hybrid\":{";
        out << "\"valid\":" << (data.hybridValid ? "true" : "false");
        if (!data.hybridValid) {
            out << ",\"reason\":";
            jsonString(out, data.hybridError);
        }
        if (data.hybridValid && data.decision.has_value()) {
            const HybridDecision& decision = *data.decision;
            out << ",\"selected_policy\":";
            jsonString(out, hybridPolicyName(decision.selectedPolicy));
            out << ",\"real_time_safe\":"
                << (decision.realTimeSafe && coreCount == 1 ? "true" : "false");
            out << ",\"decision_reason\":";
            jsonString(out, decision.reason);
            out << ",\"factors\":[";
            for (std::size_t f = 0; f < decision.factors.size(); ++f) {
                if (f > 0) {
                    out << ",";
                }
                out << "{";
                out << "\"name\":";
                jsonString(out, decision.factors[f].name);
                out << ",\"value\":";
                jsonString(out, decision.factors[f].value);
                out << ",\"description\":";
                jsonString(out, decision.factors[f].description);
                out << "}";
            }
            out << "]";
        }
        out << "},";
    }

    // ------------------------------------------------------------------
    // Adaptive decision (adaptive mode)
    // ------------------------------------------------------------------
    if (data.recommendation.has_value()) {
        out << "\"adaptive\":{";
        if (data.classification.has_value()) {
            const WorkloadClassification& classification =
                *data.classification;
            out << "\"classification\":{";
            out << "\"valid\":" << (classification.valid ? "true" : "false");
            out << ",\"type\":";
            jsonString(out, workloadTypeName(classification.type));
            out << ",\"compute_mix\":";
            jsonString(out, computeMixName(classification.computeMix));
            out << ",\"cpu_io_ratio\":";
            if (classification.cpuIoRatio.has_value()) {
                jsonNumber(out, *classification.cpuIoRatio);
            } else {
                out << "null";
            }
            out << ",\"real_time_present\":"
                << (classification.realTimePresent ? "true" : "false");
            out << ",\"periodic_present\":"
                << (classification.periodicPresent ? "true" : "false");
            out << ",\"utilization\":";
            if (classification.hasUtilization) {
                jsonNumber(out, classification.totalUtilization);
            } else {
                out << "null";
            }
            out << "}";
        }
        if (data.recommendation.has_value()) {
            const SchedulingRecommendation& recommendation =
                *data.recommendation;
            out << ",\"recommendation\":{";
            out << "\"scheduler\":";
            jsonString(out, recommendation.schedulerKey());
            out << ",\"real_time_safe\":"
                << (recommendation.realTimeSafe ? "true" : "false");
            out << ",\"reason\":";
            jsonString(out, recommendation.reason);
            out << "}";
        }
        out << "},";
    }

    // ------------------------------------------------------------------
    // Schedulability analysis (actual analyzers)
    // ------------------------------------------------------------------
    out << "\"analysis\":{";
    out << "\"edf\":";
    writeAnalysisResult(out, data.edfAnalysis);
    out << ",\"rm\":";
    writeAnalysisResult(out, data.rmAnalysis);
    if (data.gedfAnalysis.has_value()) {
        out << ",\"gedf\":";
        writeAnalysisResult(out, *data.gedfAnalysis);
        if (data.gedfMaxUtilization.has_value()) {
            out << ",\"gedf_max_utilization\":";
            jsonNumber(out, *data.gedfMaxUtilization);
        }
    }
    out << "},";

    // ------------------------------------------------------------------
    // Execution (the real ExecutionResult)
    // ------------------------------------------------------------------
    if (data.executionSkipped) {
        out << "\"execution\":{";
        out << "\"skipped\":true,\"reason\":";
        jsonString(out, data.executionSkipReason);
        out << "}";
    } else {
        const DeadlineAnalyzer deadlineAnalyzer;
        const OverallDeadlineResult deadlines =
            deadlineAnalyzer.analyze(workload, result);

        // Per-core activity derived from the trace using the same
        // conventions as the CLI metric blocks, plus the engine's own
        // migration/stealing accounting.
        std::vector<PerCoreJson> perCore(coreCount);
        for (std::size_t c = 0; c < coreCount; ++c) {
            perCore[c].coreId = c;
        }
        const std::vector<CoreExecutionMetrics> coreMetrics =
            result.perCoreMetrics();
        for (std::size_t c = 0;
             c < coreMetrics.size() && c < coreCount; ++c) {
            perCore[c].busyTime = coreMetrics[c].busyTime;
            perCore[c].idleTime = coreMetrics[c].idleTime;
            perCore[c].utilization = coreMetrics[c].utilization;
        }
        const std::vector<int>& migrationsPerCore = result.migrationsPerCore();
        const std::vector<int>& stealsPerCore = result.stealsPerCore();

        std::map<std::string, int> eventCounts;
        std::vector<std::set<int>> tasksSeen(coreCount);
        for (const TraceEvent& event : result.trace()) {
            eventCounts[eventCountName(event.type)]++;
            if (!event.coreId.has_value()) {
                continue;
            }
            const std::size_t cid = static_cast<std::size_t>(*event.coreId);
            if (cid >= coreCount) {
                continue;
            }
            if (event.type == EventType::CPU_STARTED) {
                perCore[cid].contextSwitches++;
                if (event.taskId.has_value()) {
                    tasksSeen[cid].insert(*event.taskId);
                }
            } else if (event.type == EventType::PREEMPTED) {
                perCore[cid].preemptions++;
            }
        }
        for (std::size_t c = 0; c < coreCount; ++c) {
            perCore[c].distinctTasks =
                static_cast<int>(tasksSeen[c].size());
            perCore[c].migrations =
                (c < migrationsPerCore.size()) ? migrationsPerCore[c] : 0;
            perCore[c].steals =
                (c < stealsPerCore.size()) ? stealsPerCore[c] : 0;
        }


        out << "\"execution\":{";
        out << "\"skipped\":false,";
        out << "\"success\":true,";
        out << "\"total_time\":" << result.totalTime() << ",";
        out << "\"cpu_busy_time\":" << result.cpuBusyTime() << ",";
        out << "\"cpu_idle_time\":" << result.cpuIdleTime() << ",";
        out << "\"capacity_utilization\":";
        jsonNumber(out, result.overallCapacityUtilization());
        out << ",";
        out << "\"all_completed\":"
            << (result.allCompleted() ? "true" : "false") << ",";
        out << "\"completions\":{";
        bool firstCompletion = true;
        for (const Task& task : workload) {
            const std::optional<int> completion =
                result.completionTime(task.getId());
            if (!completion.has_value()) {
                continue;
            }
            if (!firstCompletion) {
                out << ",";
            }
            out << "\"" << task.getId() << "\":" << *completion;
            firstCompletion = false;
        }
        out << "},";
        long long turnaroundSum = 0, waitingSum = 0, responseSum = 0;
        int maxResponse = 0;
        std::size_t latencyCount = 0, responseCount = 0;
        out << "\"latency\":{\"tasks\":[";
        for (const Task& task : workload) {
            const auto latency = result.taskLatency(task);
            if (!latency) continue;
            if (latencyCount++) out << ",";
            turnaroundSum += latency->turnaround;
            waitingSum += latency->readyWaiting;
            out << "{\"task_id\":" << task.getId()
                << ",\"completion\":" << latency->completion
                << ",\"turnaround\":" << latency->turnaround
                << ",\"waiting\":" << latency->readyWaiting
                << ",\"first_cpu_start\":";
            if (latency->firstCpuStart) out << *latency->firstCpuStart;
            else out << "null";
            out << ",\"response\":";
            if (latency->response) {
                out << *latency->response;
                responseSum += *latency->response;
                maxResponse = std::max(maxResponse, *latency->response);
                ++responseCount;
            } else {
                out << "null";
            }
            out << "}";
        }
        out << "],\"task_count\":" << latencyCount
            << ",\"response_count\":" << responseCount
            << ",\"turnaround_sum\":" << turnaroundSum
            << ",\"waiting_sum\":" << waitingSum
            << ",\"response_sum\":" << responseSum
            << ",\"max_response\":";
        if (responseCount) out << maxResponse;
        else out << "null";
        out << "},";
        if (result.allCompleted()) {
            long long softTardiness = 0;
            for (const Task& task : workload) {
                if (deadlineClassFor(task) !=
                    DeadlineClass::SOFT_REAL_TIME) continue;
                const auto completed = result.completionTime(task.getId());
                if (completed) {
                    const auto due = static_cast<long long>(task.getArrivalTime()) + task.getDeadline();
                    softTardiness += std::max(0LL, *completed - due);
                }
            }
            const auto hardMisses = std::count_if(workload.begin(), workload.end(),
                [&](const Task& task) {
                    if (deadlineClassFor(task) !=
                        DeadlineClass::HARD_REAL_TIME) return false;
                    const auto completed = result.completionTime(task.getId());
                    return !completed || *completed >
                        static_cast<long long>(task.getArrivalTime()) + task.getDeadline();
                });
            out << "\"hard_deadline_misses\":" << hardMisses << ",";
            // Lexicographic cost. All trials have the same task/response
            // denominators and CPU demand, so integer sums compare exactly.
            out << "\"comparison_key\":[" << deadlines.missedCount << ","
                << turnaroundSum << "," << maxResponse << "," << responseSum << ","
                << result.totalTime() << "," << eventCounts["CPU"] << "],";
            out << "\"soft_deadline_tardiness\":" << softTardiness
                << ",\"selection_key\":[" << hardMisses << "," << deadlines.missedCount << ","
                << softTardiness << ",";
            if (c.computeMix == ComputeMix::IO_BOUND) {
                out << maxResponse << "," << responseSum << "," << turnaroundSum << ",";
            } else {
                out << turnaroundSum << "," << maxResponse << "," << responseSum << ",";
            }
            out << result.totalTime() << "," << eventCounts["CPU"] << "],";
            const auto& policy = data.run.mode;
            const bool analyticProof =
                (coreCount == 1 && policy == "edf" && data.edfAnalysis.schedulable()) ||
                (coreCount == 1 && policy == "rm" && data.rmAnalysis.schedulable()) ||
                (policy == "phase17" && data.gedfAnalysis && data.gedfAnalysis->schedulable());
            out << "\"applicable_analytic_proof\":" << (analyticProof ? "true" : "false") << ",";
            const bool hasPeriods = std::any_of(workload.begin(), workload.end(),
                [](const Task& task) { return task.getPeriod() > 0; });
            const bool variedPriorities = workload.taskCount() > 0 &&
                std::any_of(workload.begin(), workload.end(), [&](const Task& task) {
                    return task.getPriority() != workload[0].getPriority();
                });
            const bool fallback = ((policy == "edf" || policy == "phase16" || policy == "phase17") &&
                                   deadlines.taskResults.empty()) ||
                                  (policy == "rm" && !hasPeriods) ||
                                  (policy == "priority" && !variedPriorities);
            const bool wrapperOrBaseline = policy == "adaptive" || policy == "hybrid" ||
                policy == "phase13" || policy == "phase14" || policy == "phase15" ||
                policy == "balanced-hybrid" || policy == "lowestid";
            out << "\"tie_break_priority\":" << (fallback ? 2 : wrapperOrBaseline ? 1 : 0) << ",";
        }

        out << "\"deadlines\":{";
        out << "\"tasks\":[";
        for (std::size_t d = 0; d < deadlines.taskResults.size(); ++d) {
            if (d > 0) {
                out << ",";
            }
            const TaskDeadlineResult& taskResult = deadlines.taskResults[d];
            out << "{";
            out << "\"task_id\":" << taskResult.taskId << ",";
            out << "\"completion\":";
            if (taskResult.completionTime.has_value()) {
                out << *taskResult.completionTime;
            } else {
                out << "null";
            }
            out << ",\"deadline\":" << taskResult.deadline;
            out << ",\"met\":" << (taskResult.metDeadline ? "true" : "false");
            out << "}";
        }
        out << "],";
        out << "\"all_met\":";
        out << (deadlines.allDeadlinesMet ? "true" : "false");
        out << ",\"met_count\":"
            << (deadlines.taskResults.size() - deadlines.missedCount);
        out << ",\"missed\":" << deadlines.missedCount;
        out << ",\"assessed_count\":" << deadlines.taskResults.size();
        out << "},";
        out << "\"per_core\":[";
        for (std::size_t c = 0; c < perCore.size(); ++c) {
            if (c > 0) {
                out << ",";
            }
            const PerCoreJson& pc = perCore[c];
            out << "{";
            out << "\"core\":" << pc.coreId << ",";
            if (c < coreMetrics.size() && !result.corePolicy(c).empty()) {
                out << "\"policy\":";
                jsonString(out, result.corePolicy(c));
                out << ",";
            }
            if (c < coreMetrics.size() && result.coreQuantum(c) > 0)
                out << "\"quantum\":" << result.coreQuantum(c) << ",";
            out << "\"busy\":" << pc.busyTime << ",";
            out << "\"idle\":" << pc.idleTime << ",";
            out << "\"utilization\":";
            jsonNumber(out, pc.utilization);
            out << ",\"tasks\":" << pc.distinctTasks << ",";
            out << "\"context_switches\":" << pc.contextSwitches << ",";
            out << "\"preemptions\":" << pc.preemptions << ",";
            out << "\"migrations\":" << pc.migrations << ",";
            out << "\"steals\":" << pc.steals;
            out << "}";
        }
        out << "],";
        out << "\"totals\":{";
        out << "\"migrations\":" << result.totalMigrations() << ",";
        out << "\"steals\":" << result.totalSteals() << ",";
        out << "\"context_switches\":" << eventCounts["CPU"] << ",";
        out << "\"preemptions\":" << eventCounts["PREEMPTED"];
        out << "},";
        out << "\"event_counts\":{";
        const char* eventOrder[] = {
            "ARRIVED", "COMPLETED", "CPU", "CPU_COMPLETED",
            "IO", "IO_COMPLETED", "CPU_IDLE", "PREEMPTED", "MIGRATED",
            "STOLEN",
        };
        bool firstEvent = true;
        for (const char* name : eventOrder) {
            if (!firstEvent) {
                out << ",";
            }
            jsonString(out, name);
            out << ":" << eventCounts[name];
            firstEvent = false;
        }
        out << "},";
        out << "\"queue\":{";
        out << "\"mode\":";
        jsonString(out, result.queueMode());
        out << ",\"max_ready\":" << result.readyQueueMaxLength();
        out << ",\"successful_enqueues\":"
            << result.readyQueueTotalEnqueues();
        out << "},";
        out << "\"events\":[";
        bool firstEventEntry = true;
        for (const TraceEvent& event : result.trace()) {
            if (!firstEventEntry) {
                out << ",";
            }
            out << "{";
            out << "\"time\":" << event.startTime << ",";
            out << "\"type\":";
            jsonString(out, eventCountName(event.type));
            if (event.taskId.has_value()) {
                out << ",\"task\":" << *event.taskId;
            }
            if (event.coreId.has_value()) {
                out << ",\"core\":" << *event.coreId;
            }
            if (event.type == EventType::PREEMPTED && event.coreId) {
                out << ",\"reason\":";
                jsonString(out, event.quantumExpired ? "quantum" : "priority");
            }
            if (!event.dispatchPolicy.empty()) {
                out << ",\"dispatch_policy\":";
                jsonString(out, event.dispatchPolicy);
            }
            if ((data.run.scheduler == "dqrr" || !event.dispatchPolicy.empty()) && event.sliceBudget) {
                out << ",\"slice_budget\":" << *event.sliceBudget;
            }
            if (event.targetCoreId.has_value()) {
                out << ",\"target_core\":" << *event.targetCoreId;
            }
            out << "}";
            firstEventEntry = false;
        }
        out << "]";
        out << "}";
    }

    // ------------------------------------------------------------------
    // Phase 17 feasibility verdict
    // ------------------------------------------------------------------
    if (data.feasibilityResult.has_value()) {
        out << ",";
        out << "\"feasibility\":{";
        out << "\"verdict\":";
        jsonString(out, *data.feasibilityResult);
        out << "}";
    }

    out << "}\n";
}

} // namespace experiment
} // namespace ahs
