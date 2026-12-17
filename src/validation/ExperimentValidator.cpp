#include "ExperimentValidator.h"
#include "../api/ApiJson.h"
#include "../execution/ExecutionEngine.h"
#include "../reproducibility/ExperimentCanonical.h"
#include "../reproducibility/SoftwareIdentity.h"
#include "../realtime/DeadlineAnalyzer.h"
#include "../realtime/UtilizationAnalyzer.h"
#include "../application/SchedulerNames.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <map>
#include <limits>

namespace ahs {
namespace validation {

using namespace ahs::app;

ValidationReport ExperimentValidator::validateDocument(const api::JsonValue& doc) {
    ValidationReport report;
    const auto addError = [&](const char* message) { report.addError(message); };
    const auto integer = [](const api::JsonValue& object, const char* field) {
        const auto* value = object.find(field);
        return value ? value->asInteger() : std::nullopt;
    };
    const auto matchesTime = [&](const api::JsonValue& row, const char* field, std::optional<long long> expected) {
        const auto* value = row.find(field);
        return value && (expected ? integer(row, field) == expected : value->isNull());
    };
    const auto* exec = doc.find("execution");
    const auto* workload = doc.find("workload");
    if (integer(doc, "schema") != 1 || !exec || !exec->isObject() || !workload || !workload->isObject()) {
        addError("result requires schema 1, workload, and execution data");
    } else if (const auto* skipped = exec->find("skipped"); !skipped || skipped->asBoolean() != false) {
        addError("result does not contain a completed execution");
    } else {
        const auto cores = integer(doc, "core_count").value_or(0);
        const auto busy = integer(*exec, "cpu_busy_time").value_or(-1);
        const auto idle = integer(*exec, "cpu_idle_time").value_or(-1);
        const auto elapsed = integer(*exec, "total_time").value_or(-1);
        const auto* utilization = exec->find("capacity_utilization");
        const auto cap = utilization ? utilization->asNumber().value_or(-1) : -1;
        if (cores < 1 || cores > static_cast<long long>(kMaxSimulatedCores) ||
            busy < 0 || idle < 0 || elapsed < 0 || busy > std::numeric_limits<int>::max() ||
            idle > std::numeric_limits<int>::max() || elapsed > std::numeric_limits<int>::max() ||
            busy + idle != elapsed * cores ||
            std::fabs(cap - (elapsed ? static_cast<double>(busy) / (elapsed * cores) : 0.0)) > 0.000005) {
            addError("execution timing or utilization disagrees with busy, idle, elapsed, or core count");
        }
        const auto* perCore = exec->find("per_core");
        long long perCoreBusy = 0, perCoreIdle = 0;
        std::vector<bool> seen(cores >= 1 && cores <= static_cast<long long>(kMaxSimulatedCores) ? cores : 0);
        if (!perCore || !perCore->isArray() || perCore->size() != seen.size()) {
            addError("per-core accounting is missing or has the wrong size");
        } else {
            for (const auto& core : *perCore->asArray()) {
                const auto id = integer(core, "core").value_or(-1);
                const auto b = integer(core, "busy").value_or(-1);
                const auto i = integer(core, "idle").value_or(-1);
                if (id < 0 || id >= cores || seen[id] || b < 0 || i < 0 ||
                    b > std::numeric_limits<int>::max() || i > std::numeric_limits<int>::max() || b + i != elapsed) {
                    addError("invalid or duplicate per-core accounting row");
                    continue;
                }
                seen[id] = true;
                perCoreBusy += b;
                perCoreIdle += i;
                const auto* utilization = core.find("utilization");
                const double expected = elapsed ? static_cast<double>(b) / elapsed : 0.0;
                if (!utilization || std::fabs(utilization->asNumber().value_or(-1) - expected) > 0.000005)
                    addError("per-core utilization disagrees with busy and elapsed ticks");
            }
            if (perCoreBusy != busy || perCoreIdle != idle) addError("per-core totals disagree with execution totals");
        }
        const auto* completions = exec->find("completions");
        const auto* tasks = workload->find("tasks");
        const auto* events = exec->find("events");
        const auto* complete = exec->find("all_completed");
        const auto* deadlineData = exec->find("deadlines");
        const auto* deadlineTasks = deadlineData ? deadlineData->find("tasks") : nullptr;
        if (!completions || !completions->isObject() || !tasks || !tasks->isArray() || !events || !events->isArray() ||
            !complete || complete->asBoolean() != true || completions->size() != tasks->size() ||
            !deadlineTasks || !deadlineTasks->isArray()) {
            addError("completed tasks, trace events or assessed deadlines are missing");
        } else {
            const auto* latency = exec->find("latency");
            struct TaskLatency {
                long long completion;
                long long turnaround;
                long long waiting;
                std::optional<long long> firstCpu;
                std::optional<long long> response;
            };
            std::map<long long, long long> finished;
            std::map<long long, long long> firstCpuStarts;
            std::map<long long, TaskLatency> expectedLatencies;
            long long last = 0;
            for (const auto& event : *events->asArray()) {
                const auto tick = integer(event, "time").value_or(-1);
                if (tick < last || tick > elapsed) {
                    addError("trace event outside its ordered execution interval");
                    continue;
                }
                last = tick;
                const auto* kind = event.find("type");
                if (kind && kind->asString() && *kind->asString() == "COMPLETED") {
                    const auto id = integer(event, "task");
                    if (!id || !finished.emplace(*id, tick).second) addError("invalid or duplicate traced completion");
                } else if (kind && kind->asString() && *kind->asString() == "CPU") {
                    if (const auto id = integer(event, "task")) firstCpuStarts.try_emplace(*id, tick);
                }
            }
            if (finished.size() != tasks->size()) addError("trace completion count disagrees with the workload");
            std::map<long long, std::pair<long long, long long>> assessed;
            for (const auto& task : *tasks->asArray()) {
                const auto id = integer(task, "id").value_or(-1);
                const auto arrival = integer(task, "arrival").value_or(-1);
                const auto deadline = integer(task, "deadline").value_or(-1);
                const auto finish = integer(*completions, std::to_string(id).c_str()).value_or(-1);
                const auto traced = finished.find(id);
                if (id < 0 || arrival < 0 || deadline < 0 || arrival > std::numeric_limits<int>::max() ||
                    deadline > std::numeric_limits<int>::max() || finish < arrival || finish > elapsed ||
                    traced == finished.end() || traced->second != finish) {
                    addError("completion does not match task arrival, execution, or trace");
                    continue;
                }
                if (deadline > 0) assessed.emplace(id, std::make_pair(arrival + deadline, finish));
                if (latency) {
                    const auto* phases = task.find("phases");
                    if (!phases || !phases->isArray() || phases->size() == 0) {
                        addError("task phases are required to validate latency");
                        continue;
                    }
                    long long service = 0;
                    bool hasCpu = false;
                    for (const auto& phase : *phases->asArray()) {
                        const auto duration = integer(phase, "duration").value_or(-1);
                        const auto* type = phase.find("type");
                        const auto* name = type ? type->asString() : nullptr;
                        if (duration <= 0 || duration > std::numeric_limits<int>::max() ||
                            !name || (*name != "CPU" && *name != "IO")) {
                            addError("invalid phase in task latency calculation");
                            continue;
                        }
                        service += duration;
                        hasCpu |= *name == "CPU";
                    }
                    const auto start = firstCpuStarts.find(id);
                    std::optional<long long> firstCpu, response;
                    if (start != firstCpuStarts.end()) {
                        firstCpu = start->second;
                        response = *firstCpu - arrival;
                    }
                    const auto turnaround = finish - arrival;
                    if (service > turnaround || hasCpu != firstCpu.has_value() ||
                        (firstCpu && (*firstCpu < arrival || *firstCpu >= finish))) {
                        addError("task latency disagrees with service time or first CPU dispatch");
                    }
                    expectedLatencies.emplace(id, TaskLatency{finish, turnaround, turnaround - service,
                                                              firstCpu, response});
                }
            }
            long long met = 0;
            for (const auto& row : *deadlineTasks->asArray()) {
                const auto found = assessed.find(integer(row, "task_id").value_or(-1));
                if (found == assessed.end()) { addError("unexpected or duplicate assessed deadline"); continue; }
                const auto [due, finish] = found->second;
                const auto* status = row.find("met");
                const bool onTime = finish <= due;
                met += onTime;
                if (integer(row, "deadline") != due || integer(row, "completion") != finish ||
                    !status || status->asBoolean() != onTime) addError("deadline outcome disagrees with completion");
                assessed.erase(found);
            }
            const auto count = static_cast<long long>(deadlineTasks->size());
            const auto* allMet = deadlineData->find("all_met");
            if (!assessed.empty() || integer(*deadlineData, "assessed_count") != count ||
                integer(*deadlineData, "met_count") != met || integer(*deadlineData, "missed") != count - met ||
                !allMet || allMet->asBoolean() != (met == count))
                addError("deadline totals disagree with assessed tasks");

            if (latency) {
                const auto* rows = latency->find("tasks");
                long long turnaroundSum = 0, waitingSum = 0, responseSum = 0, responseCount = 0;
                std::optional<long long> maxResponse;
                for (const auto& [id, task] : expectedLatencies) {
                    turnaroundSum += task.turnaround;
                    waitingSum += task.waiting;
                    if (task.response) {
                        responseSum += *task.response;
                        ++responseCount;
                        maxResponse = std::max(maxResponse.value_or(0), *task.response);
                    }
                }
                if (!rows || !rows->isArray() || rows->size() != tasks->size() ||
                    integer(*latency, "task_count") != static_cast<long long>(tasks->size()) ||
                    integer(*latency, "response_count") != responseCount ||
                    integer(*latency, "turnaround_sum") != turnaroundSum ||
                    integer(*latency, "waiting_sum") != waitingSum ||
                    integer(*latency, "response_sum") != responseSum ||
                    !matchesTime(*latency, "max_response", maxResponse)) {
                    addError("latency totals disagree with workload, completions, or trace");
                }
                if (rows && rows->isArray()) {
                    for (const auto& row : *rows->asArray()) {
                        const auto found = expectedLatencies.find(integer(row, "task_id").value_or(-1));
                        if (found == expectedLatencies.end()) {
                            addError("invalid or duplicate task latency row");
                            continue;
                        }
                        const auto& task = found->second;
                        if (integer(row, "completion") != task.completion ||
                            integer(row, "turnaround") != task.turnaround ||
                            integer(row, "waiting") != task.waiting ||
                            !matchesTime(row, "first_cpu_start", task.firstCpu) ||
                            !matchesTime(row, "response", task.response))
                            addError("task latency disagrees with workload, completion, or trace");
                        expectedLatencies.erase(found);
                    }
                }
            }
        }
    }
    return report;
}

static bool isValidScheduler(const std::string& id) {
    return ahs::app::parseSchedulerId(id).has_value();
}

// Independent utilization calculation (not calling same analyzer code path? We'll recompute manually)
static double independentUtilization(const Workload& workload) {
    double total = 0.0;
    for (auto& task : workload.tasks()) {
        // Check period validity
        if (task.getPeriod() <= 0) return -1;
        long long cpu = 0;
        for (auto& ph : task.getPhases()) if (ph.type == PhaseType::CPU) cpu += ph.duration;
        total += (double)cpu / (double)task.getPeriod();
    }
    return total;
}

// Independent busy time sum
static long long independentBusySum(const ahs::app::ExperimentResult& result) {
    long long sum = 0;
    for (auto& pc : result.perCore) sum += pc.busyTime;
    return sum;
}
static long long independentIdleSum(const ahs::app::ExperimentResult& result) {
    long long sum = 0;
    for (auto& pc : result.perCore) sum += pc.idleTime;
    return sum;
}

ValidationReport ExperimentValidator::validate(const ahs::app::ExperimentRequest& request,
                                               const Workload& workload,
                                               const ahs::app::ExperimentResult& result) {
    ValidationReport report;
    // Required field checks
    if (result.taskCount != workload.taskCount()) {
        report.addError("taskCount mismatch: result " + std::to_string(result.taskCount) + " vs workload " + std::to_string(workload.taskCount()));
    }
    if (result.coreCount != request.coreCount) {
        report.addError("coreCount mismatch: result " + std::to_string(result.coreCount) + " vs request " + std::to_string(request.coreCount));
    }
    if (result.scheduler != request.scheduler) {
        // Scheduler may be normalized? Allow apiSchedulerId equivalence
        std::string reqNorm = ahs::app::apiSchedulerId(request.scheduler);
        std::string resNorm = ahs::app::apiSchedulerId(result.scheduler);
        if (reqNorm != resNorm) report.addError("scheduler mismatch: result " + result.scheduler + " vs request " + request.scheduler);
    }
    if (!isValidScheduler(result.scheduler)) {
        report.addError("invalid scheduler in result: " + result.scheduler);
    }
    // Include base validation
    auto base = validate(result);
    for (auto& e : base.errors) report.addError(e);
    for (auto& w : base.warnings) report.addWarning(w);

    // Workload vs result traceability: ensure every workload task id appears in completions if executed and vice versa
    std::set<int> workloadIds;
    for (auto& t : workload.tasks()) workloadIds.insert(t.getId());
    std::set<int> completionIds;
    for (auto& kv : result.completions) completionIds.insert(kv.first);
    for (const auto& task : workload.tasks()) {
        const auto completion = result.completions.find(task.getId());
        if (completion != result.completions.end() && completion->second < task.getArrivalTime()) {
            report.addError("completion precedes arrival for task " + std::to_string(task.getId()));
        }
    }
    if (result.executed && !std::includes(workloadIds.begin(), workloadIds.end(),
                                         completionIds.begin(), completionIds.end())) {
        report.addError("completion ids contain an unknown task");
    }
    // If executed and allCompleted, completions should equal workloadIds
    if (result.executed && result.allCompleted) {
        if (workloadIds != completionIds) {
            report.addError("completion ids mismatch for allCompleted");
        }
    }
    // If workload hash via canonical should match identity? Not checked here; manifest does.

    // Cross-validation: independent busy/idle sum
    const auto busySum = independentBusySum(result);
    if (busySum != result.busyTime) {
        report.addError("busyTime mismatch: sum perCore " + std::to_string(busySum) + " vs busyTime " + std::to_string(result.busyTime));
    }
    const auto idleSum = independentIdleSum(result);
    if (idleSum != result.idleTime) {
        report.addError("idleTime mismatch: sum perCore " + std::to_string(idleSum) + " vs idleTime " + std::to_string(result.idleTime));
    }
    // Utilization cross-check
    if (result.utilization.has_value() && workload.taskCount() > 0) {
        double indU = independentUtilization(workload);
        if (indU >= 0 && std::fabs(indU - *result.utilization) > 1e-9) {
            report.addError("utilization mismatch: independent " + std::to_string(indU) + " vs result " + std::to_string(*result.utilization));
        }
    }
    // Deadline cross-check via independent analyzer (recompute deadlines)
    if (result.analyses.deadlines.has_value() && result.engineResult.has_value()) {
        // Independent deadline check: for each task, met if completion <= deadline
        std::set<int> deadlineIds;
        for (const auto& assessment : result.analyses.deadlines->taskResults) {
            const auto task = std::find_if(workload.begin(), workload.end(), [&](const Task& t) {
                return t.getId() == assessment.taskId && t.getDeadline() > 0;
            });
            if (task == workload.end() || !deadlineIds.insert(assessment.taskId).second) {
                report.addError("unexpected or duplicate assessed deadline task ID");
                continue;
            }
            const auto deadline = absoluteDeadline(*task);
            const auto completion = result.completions.find(assessment.taskId);
            const bool completed = completion != result.completions.end();
            const bool met = completed && completion->second <= deadline;
            if (assessment.deadline != deadline || assessment.metDeadline != met ||
                assessment.completed != completed ||
                (completed && assessment.completionTime != completion->second)) {
                report.addError("deadline assessment mismatch for task " +
                                std::to_string(assessment.taskId));
            }
        }
        const auto expectedDeadlines = std::count_if(workload.begin(), workload.end(),
            [](const Task& task) { return task.getDeadline() > 0; });
        if (deadlineIds.size() != static_cast<std::size_t>(expectedDeadlines)) {
            report.addError("missing assessed deadline task");
        }
        int actualMissed = 0;
        for (auto& dr : result.analyses.deadlines->taskResults) if (!dr.metDeadline) actualMissed++;
        if (actualMissed != (int)result.analyses.deadlines->missedCount) {
            report.addError("missedCount mismatch");
        }
    }

    // Task IDs traceability: ensure no duplicate ids in workload
    std::set<int> seen;
    for (auto& t : workload.tasks()) {
        if (!seen.insert(t.getId()).second) report.addError("duplicate task id in workload: " + std::to_string(t.getId()));
    }

    // Core count bounds
    if (result.coreCount < 1 || result.coreCount > 64) {
        report.addError("coreCount out of bounds");
    }

    // CPU/IO accounting independent
    long long cpuDemand = 0, ioDemand = 0;
    for (auto& task : workload.tasks()) {
        for (auto& ph : task.getPhases()) {
            if (ph.type == PhaseType::CPU) cpuDemand += ph.duration;
            else ioDemand += ph.duration;
        }
    }
    if (cpuDemand != result.cpuDemand) report.addError("cpuDemand mismatch: workload " + std::to_string(cpuDemand) + " vs result " + std::to_string(result.cpuDemand));
    if (ioDemand != result.ioDemand) report.addError("ioDemand mismatch");

    return report;
}

ValidationReport ExperimentValidator::validate(const ahs::app::ExperimentResult& result) {
    ValidationReport report;
    // Status checks
    if (result.status == ExperimentResult::Status::SUCCESS) {
        if (result.errors.size() != 0) report.addWarning("SUCCESS status but errors present");
    }
    // Executed vs skipped
    if (result.executed) {
        if (result.totalTime < 0) report.addError("totalTime negative");
        if (result.busyTime < 0 || result.idleTime < 0) report.addError("busy/idle negative");
        if (result.perCore.size() != result.coreCount) {
            report.addError("perCore size " + std::to_string(result.perCore.size()) + " != coreCount " + std::to_string(result.coreCount));
        }
        for (size_t i = 0; i < result.perCore.size(); ++i) {
            auto& pc = result.perCore[i];
            if (static_cast<long long>(pc.busyTime) + pc.idleTime != result.totalTime) {
                report.addError("core " + std::to_string(i) + " busy+idle != totalTime");
            }
            double expectedUtil = result.totalTime > 0 ? (double)pc.busyTime / (double)result.totalTime : 0.0;
            if (!std::isfinite(pc.utilization) || std::fabs(pc.utilization - expectedUtil) > 1e-9) {
                report.addError("core " + std::to_string(i) + " utilization mismatch");
            }
            if (pc.busyTime < 0 || pc.idleTime < 0) report.addError("core " + std::to_string(i) + " negative busy/idle");
        }
        // Capacity utilization independent: busy / (total * cores)
        if (result.coreCount > 0 && result.totalTime > 0) {
            const double expectedCap = result.busyTime /
                (static_cast<double>(result.totalTime) * result.coreCount);
            if (!std::isfinite(result.capacityUtilization) || std::fabs(expectedCap - result.capacityUtilization) > 1e-9) {
                report.addError("capacityUtilization mismatch: expected " + std::to_string(expectedCap) + " vs " + std::to_string(result.capacityUtilization));
            }
            if (result.capacityUtilization < -1e-9 || result.capacityUtilization > 1.0+1e-9) report.addError("capacityUtilization out of [0,1]");
        }
        // Completions: must be within totalTime and positive
        for (auto& kv : result.completions) {
            if (kv.second < 0 || kv.second > result.totalTime)
                report.addError("completion outside execution for task " + std::to_string(kv.first));
        }
        // Deadline consistency
        if (result.analyses.deadlines.has_value()) {
            if (result.analyses.deadlines->taskResults.size() > result.taskCount) {
                report.addError("deadline taskResults exceeds task count");
            }
        }
    } else {
        if (result.skipReason.empty()) report.addError("skipped execution without reason");
    }
    // Scheduler valid
    if (!result.scheduler.empty() && !isValidScheduler(result.scheduler)) {
        report.addError("invalid scheduler: " + result.scheduler);
    }
    return report;
}

ValidationReport ExperimentValidator::validateManifest(const reproducibility::ExperimentManifest& manifest,
                                                       const ahs::app::ExperimentResult& result) {
    ValidationReport report;
    // Traceability: manifest workloadHash vs canonical workload hash
    // We can't recompute without request; but check that manifest's resultHash matches computed from result
    std::string computed = reproducibility::ManifestBuilder::computeResultHash(result);
    if (computed != manifest.resultHash) {
        report.addError("resultHash mismatch: manifest " + manifest.resultHash + " vs computed " + computed);
    }
    if (manifest.workloadHash != manifest.identity.workloadHash) {
        report.addError("workloadHash mismatch between manifest and identity");
    }
    std::string canonicalHash = reproducibility::ExperimentCanonical::hash(manifest.canonicalRequest);
    if (canonicalHash != manifest.identity.configHash) {
        report.addError("configHash mismatch: canonical hash " + canonicalHash + " vs identity " + manifest.identity.configHash);
    }
    // Check software identity not empty
    if (manifest.software.projectVersion.empty()) report.addWarning("missing projectVersion");
    // Check completions match
    if (manifest.completions != result.completions) {
        report.addError("manifest completions != result completions");
    }
    // Include base validation
    auto base = validate(result);
    for (auto& e : base.errors) report.addError(e);
    for (auto& w : base.warnings) report.addWarning(w);
    return report;
}

} // namespace validation
} // namespace ahs
