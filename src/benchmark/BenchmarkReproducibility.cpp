#include "BenchmarkReproducibility.h"
#include "WorkloadGenerator.h"
#include "BenchmarkRunner.h"
#include "BenchmarkExporter.h"
#include "BenchmarkMetrics.h"
#include "../application/adapters/ResultAdapter.h"
#include "../application/ExperimentService.h"
#include "../application/SchedulerNames.h"
#include "../api/ApiJson.h"
#include "../workload/WorkloadParser.h"
#include "../reproducibility/ExperimentCanonical.h"
#include "../execution/ExecutionEngine.h"
#include <sstream>
#include <limits>

namespace ahs {
namespace benchmark {

ReproducibilityReport BenchmarkReproducibility::replaySaved(const api::JsonValue& cell) {
    ReproducibilityReport report;
    report.overall = report.workloadIdentical = report.engineDeterministic = "FAIL";
    auto field = [&](const char* name) -> const api::JsonValue& {
        static const api::JsonValue missing;
        const auto* value = cell.find(name);
        return value ? *value : missing;
    };
    const auto* savedText = field("workloadText").asString();
    const auto* scheduler = field("scheduler").asString();
    const auto* savedHash = field("workloadHash").asString();
    const auto cores = field("cores").asInteger();
    const auto& canonical = field("canonicalResultV1");
    const auto* metricsHash = field("metricsHashV1").asString();
    const auto valid = field("valid").asBoolean();
    if (!savedText || !scheduler || !savedHash || !cores || *cores < 1 ||
        *cores > static_cast<long long>(kMaxSimulatedCores) || !canonical.isObject() ||
        !valid.value_or(false) || field("stale").asBoolean().value_or(true)) {
        report.details = "saved cell has no replayable executed snapshot or ordered trace";
        return report;
    }
    if (!metricsHash || *metricsHash != reproducibility::ExperimentCanonical::hash(field("metrics").serialize())) {
        report.details = "saved benchmark metrics failed their hash check";
        return report;
    }
    report.workloadHash1 = *savedHash;
    report.workloadHash2 = WorkloadGenerator::fileHash(*savedText);
    if (report.workloadHash1 != report.workloadHash2) {
        report.details = "saved workload failed its hash check";
        return report;
    }
    std::istringstream text(*savedText);
    WorkloadParser parser("");
    const Workload workload = parser.parse(text);
    if (!parser.succeeded() || workload.empty()) {
        report.details = "saved workload could not be parsed";
        return report;
    }
    report.workloadIdentical = "PASS";
    app::ExperimentRequest request;
    request.scheduler = app::apiSchedulerId(*scheduler);
    request.coreCount = static_cast<std::size_t>(*cores);
    if (*scheduler == "rr") {
        const auto* field = canonical.find("quantum");
        const auto quantum = field ? field->asInteger() : std::nullopt;
        if (!quantum || *quantum <= 0 || *quantum > std::numeric_limits<int>::max()) {
            report.details = "invalid saved Round Robin quantum";
            return report;
        }
        request.roundRobinQuantum = static_cast<int>(*quantum);
    }
    for (const auto& task : workload) {
        app::TaskSpec spec;
        spec.id = task.getId();
        spec.arrival = task.getArrivalTime();
        spec.priority = task.getPriority();
        spec.deadline = task.getDeadline();
        spec.period = task.getPeriod();
        spec.wcet = task.getWcet();
        for (const auto& phase : task.getPhases()) spec.phases.push_back({phase.type, phase.duration});
        request.workload.tasks.push_back(std::move(spec));
    }
    const auto fresh = app::ExperimentService{}.run(request);
    std::ostringstream output;
    api::JsonValue actual;
    api::JsonParseError parseError;
    if (fresh.status != app::ExperimentResult::Status::SUCCESS || !fresh.executed ||
        !fresh.allCompleted || !app::ResultAdapter{}.writePhase18Json(fresh, output) ||
        !api::parseJson(output.str(), actual, parseError)) {
        report.details = "the saved workload did not complete on replay";
        return report;
    }
    const auto expectedJson = canonical.serialize();
    const auto freshJson = actual.serialize();
    auto metrics = extractMetrics(fresh);
    computeDerived(metrics, static_cast<int>(workload.taskCount()));
    api::JsonValue actualMetrics;
    const bool metricsMatch =
        api::parseJson(BenchmarkExporter::buildMetricsJson(metrics), actualMetrics, parseError) &&
        actualMetrics.serialize() == field("metrics").serialize();
    report.metricsHash1 = reproducibility::ExperimentCanonical::hash(expectedJson);
    report.metricsHash2 = reproducibility::ExperimentCanonical::hash(freshJson);
    report.passed = expectedJson == freshJson && metricsMatch;
    if (report.passed) report.overall = report.engineDeterministic = "PASS";
    report.details = report.passed ? "saved cell and ordered trace reproduced"
                                   : "replayed metrics, configuration, or ordered trace differs from the saved cell";
    return report;
}

std::string BenchmarkReproducibility::metricsFingerprint(const BenchmarkRunResult& run) {
    std::ostringstream oss;
    oss << run.metrics.totalTime << "|"
        << run.metrics.busyTime << "|"
        << run.metrics.idleTime << "|"
        << run.metrics.capacityUtilization << "|"
        << run.metrics.completedCount << "|"
        << run.metrics.missedDeadlines << "|"
        << run.metrics.contextSwitches << "|"
        << run.metrics.migrations << "|"
        << run.metrics.steals << "|"
        << run.metrics.maxReady;
    // simple hash
    std::string s = oss.str();
    uint64_t h=1469598103934665603ULL;
    for (unsigned char c: s){ h ^= c; h *=1099511628211ULL; }
    std::ostringstream hex; hex<<std::hex<<h;
    return hex.str();
}

ReproducibilityReport BenchmarkReproducibility::verify(const BenchmarkConfig& config,
                                                       const std::string& profile,
                                                       const std::string& scheduler,
                                                       int cores,
                                                       int seed) {
    ReproducibilityReport rep;
    // Generate twice
    auto cfg = config;
    // Use runner to produce two runs with same seed
    std::string benchId = "REPRO-TEST";
    auto run1 = BenchmarkRunner::runOne(cfg, profile, scheduler, cores, seed, 0, benchId);
    auto run2 = BenchmarkRunner::runOne(cfg, profile, scheduler, cores, seed, 0, benchId);
    rep.workloadHash1 = run1.spec.workloadHash;
    rep.workloadHash2 = run2.spec.workloadHash;
    rep.metricsHash1 = metricsFingerprint(run1);
    rep.metricsHash2 = metricsFingerprint(run2);
    const bool workloadSame = !run1.spec.workloadHash.empty() &&
        run1.spec.workloadText == run2.spec.workloadText && rep.workloadHash1 == rep.workloadHash2;
    std::ostringstream firstTrace, secondTrace;
    const app::ResultAdapter adapter;
    const bool metricsSame = run1.evaluable && run2.evaluable &&
        run1.rawResult && run2.rawResult &&
        run1.rawResult->allCompleted && run2.rawResult->allCompleted &&
        adapter.writePhase18Json(*run1.rawResult, firstTrace) &&
        adapter.writePhase18Json(*run2.rawResult, secondTrace) &&
        rep.metricsHash1 == rep.metricsHash2 && firstTrace.str() == secondTrace.str();
    rep.workloadIdentical = workloadSame ? "PASS" : "FAIL";
    rep.engineDeterministic = metricsSame ? "PASS" : "FAIL";
    rep.passed = workloadSame && metricsSame;
    rep.overall = rep.passed ? "PASS" : "FAIL";
    std::ostringstream details;
    details << "workload hash " << rep.workloadHash1 << " vs " << rep.workloadHash2 << "; metrics " << rep.metricsHash1 << " vs " << rep.metricsHash2;
    if (!run1.evaluable) {
        details << " first execution did not produce a valid trace";
        for (const auto& issue : run1.issues) details << "; " << issue;
    }
    if (!run2.evaluable) {
        details << " second execution did not produce a valid trace";
        for (const auto& issue : run2.issues) details << "; " << issue;
    }
    rep.details = details.str();
    return rep;
}

} // namespace benchmark
} // namespace ahs
