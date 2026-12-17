#include "BenchmarkResponseMapper.h"
#include "../benchmark/BenchmarkComparison.h"
#include "../benchmark/BenchmarkProfile.h"
#include "../application/SchedulerNames.h"
#include <sstream>

namespace ahs {
namespace api {

JsonValue BenchmarkResponseMapper::mapProfiles() const {
    JsonValue doc = JsonValue::makeObject();
    JsonValue list = JsonValue::makeArray();
    for (auto& p : ahs::benchmark::allProfiles()) {
        JsonValue item = JsonValue::makeObject();
        item.put("id", JsonValue::makeString(p.id));
        item.put("display", JsonValue::makeString(p.displayName));
        item.put("description", JsonValue::makeString(p.description));
        // kind as string for completeness
        std::string kindStr;
        switch(p.kind){
            case ahs::benchmark::ProfileKind::CPU_BOUND: kindStr="cpu_bound"; break;
            case ahs::benchmark::ProfileKind::IO_BOUND: kindStr="io_bound"; break;
            case ahs::benchmark::ProfileKind::BALANCED: kindStr="balanced"; break;
            case ahs::benchmark::ProfileKind::DEADLINE_SENSITIVE: kindStr="deadline_sensitive"; break;
            case ahs::benchmark::ProfileKind::LOW_UTILIZATION: kindStr="low_utilization"; break;
            case ahs::benchmark::ProfileKind::MEDIUM_UTILIZATION: kindStr="medium_utilization"; break;
            case ahs::benchmark::ProfileKind::HIGH_UTILIZATION: kindStr="high_utilization"; break;
            case ahs::benchmark::ProfileKind::OVERLOADED: kindStr="overloaded"; break;
            case ahs::benchmark::ProfileKind::STAGGERED_ARRIVAL: kindStr="staggered"; break;
            case ahs::benchmark::ProfileKind::BURSTY: kindStr="bursty"; break;
            case ahs::benchmark::ProfileKind::MULTICORE_BALANCED: kindStr="multicore_balanced"; break;
            case ahs::benchmark::ProfileKind::MULTICORE_IMBALANCED: kindStr="multicore_imbalanced"; break;
            case ahs::benchmark::ProfileKind::MIXED: kindStr="mixed"; break;
        }
        item.put("kind", JsonValue::makeString(kindStr));
        list.push(item);
    }
    doc.put("profiles", list);
    return doc;
}

JsonValue BenchmarkResponseMapper::mapList(const std::vector<std::string>& ids) const {
    JsonValue doc = JsonValue::makeObject();
    JsonValue arr = JsonValue::makeArray();
    for (auto& id: ids) arr.push(JsonValue::makeString(id));
    doc.put("benchmarks", arr);
    doc.put("count", JsonValue::makeInteger((long long)ids.size()));
    return doc;
}

JsonValue BenchmarkResponseMapper::mapDataset(const ahs::benchmark::BenchmarkDataset& dataset) const {
    JsonValue doc = JsonValue::makeObject();
    doc.put("benchmark_id", JsonValue::makeString(dataset.benchmarkId));
    doc.put("generated_at", JsonValue::makeString(dataset.generatedAt));
    doc.put("software_version", JsonValue::makeString(dataset.softwareVersion));
    doc.put("tool_version", JsonValue::makeString("23"));

    // config
    JsonValue cfg = JsonValue::makeObject();
    JsonValue profs = JsonValue::makeArray();
    for (auto& p: dataset.config.effectiveProfiles()) profs.push(JsonValue::makeString(p));
    cfg.put("profiles", profs);
    JsonValue schs = JsonValue::makeArray();
    for (auto& s: dataset.config.effectiveSchedulers()) schs.push(JsonValue::makeString(s));
    cfg.put("schedulers", schs);
    JsonValue cores = JsonValue::makeArray();
    for (int c: dataset.config.effectiveCores()) cores.push(JsonValue::makeInteger(c));
    cfg.put("cores", cores);
    JsonValue seeds = JsonValue::makeArray();
    for (int s: dataset.config.effectiveSeeds()) seeds.push(JsonValue::makeInteger(s));
    cfg.put("seeds", seeds);
    cfg.put("task_count", JsonValue::makeInteger(dataset.config.taskCount));
    cfg.put("repetitions", JsonValue::makeInteger(dataset.config.repetitions));
    cfg.put("benchmark_id", JsonValue::makeString(dataset.config.effectiveBenchmarkId()));
    cfg.put("canonical", JsonValue::makeString(dataset.config.canonicalString()));
    cfg.put("total_runs", JsonValue::makeInteger(dataset.config.totalRuns()));
    if (dataset.config.utilizationTarget > 0) cfg.put("utilization_target", JsonValue::makeDouble(dataset.config.utilizationTarget));
    doc.put("config", cfg);

    // summary via comparison
    size_t valid=0, failed=0;
    for (auto& r: dataset.runs) if (r.valid) valid++; else failed++;
    JsonValue summary = JsonValue::makeObject();
    summary.put("total_runs", JsonValue::makeInteger((long long)dataset.runs.size()));
    summary.put("valid_runs", JsonValue::makeInteger((long long)valid));
    summary.put("failed_runs", JsonValue::makeInteger((long long)failed));
    doc.put("summary", summary);

    // scheduler comparison (deterministic scoring)
    auto comp = ahs::benchmark::BenchmarkComparison::compareByScheduler(dataset.runs);
    JsonValue compArr = JsonValue::makeArray();
    for (auto& row: comp) {
        JsonValue r = JsonValue::makeObject();
        r.put("scheduler", JsonValue::makeString(row.scheduler));
        r.put("display", JsonValue::makeString(row.display));
        r.put("runs", JsonValue::makeInteger(row.runs));
        r.put("mean_total_time", JsonValue::makeDouble(row.meanTotalTime));
        r.put("mean_missed", JsonValue::makeDouble(row.meanMissed));
        r.put("assessed_runs", JsonValue::makeInteger(row.assessedRuns));
        r.put("mean_deadline_success", row.meanSuccessRate ?
            JsonValue::makeDouble(*row.meanSuccessRate) : JsonValue::makeNull());
        r.put("mean_utilization", JsonValue::makeDouble(row.meanUtilization));
        r.put("mean_migrations", JsonValue::makeDouble(row.meanMigrations));
        r.put("score", JsonValue::makeDouble(row.score));
        r.put("suitability", JsonValue::makeString(row.suitability));
        compArr.push(r);
    }
    doc.put("comparison", compArr);

    // raw results (authoritative per-run metrics)
    JsonValue runs = JsonValue::makeArray();
    for (auto& run: dataset.runs) {
        JsonValue r = JsonValue::makeObject();
        r.put("workload_id", JsonValue::makeString(run.spec.workloadId));
        r.put("workload_hash", JsonValue::makeString(run.spec.workloadHash));
        r.put("profile", JsonValue::makeString(run.spec.profile));
        r.put("scheduler", JsonValue::makeString(run.spec.scheduler));
        r.put("scheduler_display", JsonValue::makeString(run.spec.schedulerDisplay));
        r.put("cores", JsonValue::makeInteger(run.spec.cores));
        r.put("seed", JsonValue::makeInteger(run.spec.seed));
        r.put("repetition", JsonValue::makeInteger(run.spec.repetition));
        r.put("task_count", JsonValue::makeInteger(run.spec.taskCount));
        r.put("valid", JsonValue::makeBoolean(run.valid));
        r.put("stale", JsonValue::makeBoolean(run.stale));
        // issues array
        JsonValue iss = JsonValue::makeArray();
        for (auto& s: run.issues) iss.push(JsonValue::makeString(s));
        r.put("issues", iss);
        // metrics object (authoritative)
        JsonValue m = JsonValue::makeObject();
        m.put("total_time", JsonValue::makeInteger(run.metrics.totalTime));
        m.put("busy_time", JsonValue::makeInteger(run.metrics.busyTime));
        m.put("idle_time", JsonValue::makeInteger(run.metrics.idleTime));
        m.put("capacity_utilization", JsonValue::makeDouble(run.metrics.capacityUtilization));
        m.put("all_completed", JsonValue::makeBoolean(run.metrics.allCompleted));
        m.put("execution_skipped", JsonValue::makeBoolean(run.metrics.executionSkipped));
        m.put("skip_reason", JsonValue::makeString(run.metrics.skipReason));
        m.put("completed_count", JsonValue::makeInteger(run.metrics.completedCount));
        m.put("missed_deadlines", JsonValue::makeInteger(run.metrics.missedDeadlines));
        m.put("met_count", JsonValue::makeInteger(run.metrics.metCount));
        m.put("all_met", JsonValue::makeBoolean(run.metrics.allMet));
        m.put("context_switches", JsonValue::makeInteger(run.metrics.contextSwitches));
        m.put("preemptions", JsonValue::makeInteger(run.metrics.preemptions));
        m.put("migrations", JsonValue::makeInteger(run.metrics.migrations));
        m.put("steals", JsonValue::makeInteger(run.metrics.steals));
        m.put("queue_mode", JsonValue::makeString(run.metrics.queueMode));
        m.put("assessed_count", JsonValue::makeInteger(run.metrics.assessedDeadlines));
        m.put("turnaround_sum", JsonValue::makeInteger(run.metrics.turnaroundSum));
        m.put("waiting_sum", JsonValue::makeInteger(run.metrics.waitingSum));
        m.put("response_sum", JsonValue::makeInteger(run.metrics.responseSum));
        m.put("latency_count", JsonValue::makeInteger(run.metrics.latencyCount));
        m.put("response_count", JsonValue::makeInteger(run.metrics.responseCount));
        m.put("max_ready", JsonValue::makeInteger(run.metrics.maxReady));
        m.put("successful_enqueues", JsonValue::makeInteger(run.metrics.successfulEnqueues));
        m.put("cpu_demand", JsonValue::makeInteger(run.metrics.cpuDemand));
        m.put("io_demand", JsonValue::makeInteger(run.metrics.ioDemand));
        if (run.metrics.workloadUtilization.has_value()) m.put("workload_utilization", JsonValue::makeDouble(*run.metrics.workloadUtilization));
        else m.put("workload_utilization", JsonValue::makeString("NOT_AVAILABLE"));
        m.put("edf_status", JsonValue::makeString(run.metrics.edfStatus));
        m.put("rm_status", JsonValue::makeString(run.metrics.rmStatus));
        m.put("gedf_status", JsonValue::makeString(run.metrics.gedfStatus));
        m.put("feasibility", JsonValue::makeString(run.metrics.feasibility));
        if (run.metrics.derivedThroughput.has_value()) m.put("derived_throughput_DERIVED", JsonValue::makeDouble(*run.metrics.derivedThroughput));
        else m.put("derived_throughput_DERIVED", JsonValue::makeString("NOT_AVAILABLE"));
        if (run.metrics.derivedSuccessRate.has_value()) m.put("derived_success_rate_DERIVED", JsonValue::makeDouble(*run.metrics.derivedSuccessRate));
        else m.put("derived_success_rate_DERIVED", JsonValue::makeString("NOT_AVAILABLE"));
        if (run.metrics.derivedAvgUtil.has_value()) m.put("derived_avg_util_DERIVED", JsonValue::makeDouble(*run.metrics.derivedAvgUtil));
        else m.put("derived_avg_util_DERIVED", JsonValue::makeString("NOT_AVAILABLE"));
        if (run.metrics.derivedAvgCompletion.has_value()) m.put("derived_avg_completion_DERIVED", JsonValue::makeDouble(*run.metrics.derivedAvgCompletion));
        else m.put("derived_avg_completion_DERIVED", JsonValue::makeString("NOT_AVAILABLE"));
        // per-core breakdown (authoritative simple metrics + derived observability)
        JsonValue perCore = JsonValue::makeArray();
        for (size_t ci=0; ci<run.metrics.perCore.size(); ++ci) {
            const auto& pc = run.metrics.perCore[ci];
            JsonValue c = JsonValue::makeObject();
            c.put("core", JsonValue::makeInteger((long long)pc.coreId));
            c.put("busy", JsonValue::makeInteger(pc.busyTime));
            c.put("idle", JsonValue::makeInteger(pc.idleTime));
            c.put("utilization", JsonValue::makeDouble(pc.utilization));
            if (run.rawResult && run.rawResult->engineResult) {
                c.put("policy", JsonValue::makeString(run.rawResult->engineResult->corePolicy(ci)));
            }
            int tasks = (ci < run.metrics.tasksPerCore.size() ? run.metrics.tasksPerCore[ci] : 0);
            int cs = (ci < run.metrics.contextSwitchesPerCore.size() ? run.metrics.contextSwitchesPerCore[ci] : 0);
            int pr = (ci < run.metrics.preemptionsPerCore.size() ? run.metrics.preemptionsPerCore[ci] : 0);
            int mig = (ci < run.metrics.migrationsPerCore.size() ? run.metrics.migrationsPerCore[ci] : 0);
            int st = (ci < run.metrics.stealsPerCore.size() ? run.metrics.stealsPerCore[ci] : 0);
            c.put("tasks", JsonValue::makeInteger(tasks));
            c.put("context_switches", JsonValue::makeInteger(cs));
            c.put("preemptions", JsonValue::makeInteger(pr));
            c.put("migrations", JsonValue::makeInteger(mig));
            c.put("steals", JsonValue::makeInteger(st));
            perCore.push(c);
        }
        m.put("per_core", perCore);
        r.put("metrics", m);
        r.put("config_hash", JsonValue::makeString(run.configHash));
        r.put("software_version", JsonValue::makeString(run.softwareVersion));
        r.put("timestamp", JsonValue::makeString(run.timestamp));
        runs.push(r);
    }
    doc.put("runs", runs);

    // persistence note
    doc.put("persisted", JsonValue::makeBoolean(true));
    doc.put("persistence_path", JsonValue::makeString("benchmark_results/" + dataset.benchmarkId));

    return doc;
}

} // namespace api
} // namespace ahs
