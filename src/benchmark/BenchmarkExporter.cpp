#include "BenchmarkExporter.h"
#include "BenchmarkComparison.h"
#include "WorkloadGenerator.h"
#include "../application/SchedulerNames.h"
#include <fstream>
#include <sstream>
#include <iomanip>
#include <limits>
#include <ctime>
#include <filesystem>
#include <algorithm>
#include <map>

namespace ahs {
namespace benchmark {

// Simple JSON string escaper
static std::string jsonEscape(const std::string& s) {
    std::ostringstream out;
    out << '"';
    for (char c: s) {
        switch(c){
            case '"': out<<"\\\""; break;
            case '\\': out<<"\\\\"; break;
            case '\n': out<<"\\n"; break;
            case '\r': out<<"\\r"; break;
            case '\t': out<<"\\t"; break;
            default:
                if ((unsigned char)c < 0x20) {
                    out<<"\\u"<< std::hex << std::setw(4) << std::setfill('0') << (int)(unsigned char)c << std::dec;
                } else out<<c;
        }
    }
    out << '"';
    return out.str();
}

bool BenchmarkExporter::ensureDir(const std::string& path) {
    try {
        std::filesystem::create_directories(path);
        return true;
    } catch (...) { return false; }
}

static bool writeFileAtomic(const std::string& path, const std::string& content, std::string& error) {
    std::string tmpPath = path + ".tmp";
    {
        std::ofstream out(tmpPath);
        if (!out) { error = "cannot write " + tmpPath; return false; }
        out << content;
        if (!out) { error = "write failed " + tmpPath; return false; }
    }
    try {
        std::filesystem::rename(tmpPath, path);
        return true;
    } catch (...) {
        error = "cannot rename " + tmpPath + " to " + path;
        try { std::filesystem::remove(tmpPath); } catch (...) {}
        return false;
    }
}

std::string BenchmarkExporter::buildManifestJson(const BenchmarkDataset& dataset) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"benchmarkId\": " << jsonEscape(dataset.benchmarkId) << ",\n";
    out << "  \"generatedAt\": " << jsonEscape(dataset.generatedAt) << ",\n";
    out << "  \"softwareVersion\": " << jsonEscape(dataset.softwareVersion) << ",\n";
    out << "  \"toolVersion\": \"22\",\n";
    out << "  \"config\": {\n";
    out << "    \"profiles\": [";
    auto profs = dataset.config.effectiveProfiles();
    for (size_t i=0;i<profs.size();++i){ if(i) out<<","; out<<jsonEscape(profs[i]); }
    out << "],\n";
    out << "    \"schedulers\": [";
    auto sch = dataset.config.effectiveSchedulers();
    for (size_t i=0;i<sch.size();++i){ if(i) out<<","; out<<jsonEscape(sch[i]); }
    out << "],\n";
    out << "    \"cores\": [";
    auto cores = dataset.config.effectiveCores();
    for (size_t i=0;i<cores.size();++i){ if(i) out<<","; out<<cores[i]; }
    out << "],\n";
    out << "    \"seeds\": [";
    auto seeds = dataset.config.effectiveSeeds();
    for (size_t i=0;i<seeds.size();++i){ if(i) out<<","; out<<seeds[i]; }
    out << "],\n";
    out << "    \"taskCount\": " << dataset.config.taskCount << ",\n";
    out << "    \"repetitions\": " << dataset.config.repetitions << ",\n";
    out << "    \"baseSeed\": " << dataset.config.baseSeed << ",\n";
    if (dataset.config.utilizationTarget > 0) {
        const auto precision = out.precision();
        out << "    \"utilizationTarget\": "
            << std::setprecision(std::numeric_limits<double>::max_digits10)
            << dataset.config.utilizationTarget << ",\n";
        out.precision(precision);
    }
    out << "    \"totalRuns\": " << dataset.config.totalRuns() << ",\n";
    out << "    \"canonical\": " << jsonEscape(dataset.config.canonicalString()) << ",\n";
    out << "    \"generator\": {\n";
    out << "      \"profiles\": [\n";
    for (size_t pi=0; pi<profs.size(); ++pi) {
        auto& pid = profs[pi];
        auto genCfg = WorkloadGenerator::configForProfile(pid, dataset.config.taskCount, dataset.config.baseSeed, dataset.config.utilizationTarget);
        auto tasks = WorkloadGenerator::generateForProfile(pid, dataset.config.taskCount, dataset.config.baseSeed, dataset.config.utilizationTarget);
        auto meta = WorkloadGenerator::workloadMetadata(tasks);
        double totalWork = meta.cpuDemand + meta.ioDemand;
        double actualIoFraction = totalWork > 0 ? (static_cast<double>(meta.ioDemand) / totalWork) : 0.0;
        out << "        {\"id\":"<<jsonEscape(pid)<<",\"taskCount\":"<<tasks.size()<<",\"totalCpu\":"<<meta.cpuDemand<<",\"ioFraction\":"<<actualIoFraction<<",\"realTime\":"<<(meta.realTime?"true":"false")<<",\"utilization\":"<<meta.utilization<<",\"staggered\":"<<(genCfg.staggered?"true":"false")<<",\"bursty\":"<<(genCfg.bursty?"true":"false")<<"}";
        if (pi+1<profs.size()) out << ",";
        out << "\n";
    }
    out << "      ]\n";
    out << "    }\n";
    out << "  },\n";
    out << "  \"summary\": {\n";
    size_t valid=0, failed=0;
    for (auto& r: dataset.runs) if (r.valid) valid++; else failed++;
    out << "    \"totalRuns\": " << dataset.runs.size() << ",\n";
    out << "    \"validRuns\": " << valid << ",\n";
    out << "    \"failedRuns\": " << failed << "\n";
    out << "  },\n";
    out << "  \"runs\": [\n";
    for (size_t i=0;i<dataset.runs.size();++i){
        auto& r = dataset.runs[i];
        out << "    {";
        out << "\"workloadId\":"<<jsonEscape(r.spec.workloadId)<<",";
        out << "\"workloadHash\":"<<jsonEscape(r.spec.workloadHash)<<",";
        out << "\"profile\":"<<jsonEscape(r.spec.profile)<<",";
        out << "\"scheduler\":"<<jsonEscape(r.spec.scheduler)<<",";
        out << "\"schedulerDisplay\":"<<jsonEscape(r.spec.schedulerDisplay)<<",";
        out << "\"cores\":"<<r.spec.cores<<",";
        out << "\"seed\":"<<r.spec.seed<<",";
        out << "\"repetition\":"<<r.spec.repetition<<",";
        out << "\"taskCount\":"<<r.spec.taskCount<<",";
        out << "\"valid\":"<<(r.valid?"true":"false")<<",";
        out << "\"stale\":"<<(r.stale?"true":"false");
        out << "}";
        if (i+1 < dataset.runs.size()) out << ",";
        out << "\n";
    }
    out << "  ]\n";
    out << "}\n";
    return out.str();
}

std::string BenchmarkExporter::buildSummaryJson(const BenchmarkDataset& dataset) {
    // Aggregate by scheduler
    auto comp = BenchmarkComparison::compareByScheduler(dataset.runs);
    std::ostringstream out;
    out << "{\n";
    out << "  \"benchmarkId\": " << jsonEscape(dataset.benchmarkId) << ",\n";
    out << "  \"schedulerComparison\": [\n";
    for (size_t i=0;i<comp.size();++i){
        auto& r = comp[i];
        out << "    {";
        out << "\"scheduler\":"<<jsonEscape(r.scheduler)<<",";
        out << "\"display\":"<<jsonEscape(r.display)<<",";
        out << "\"runs\":"<<r.runs<<",";
        out << "\"meanTotalTime\":"<<std::fixed<<std::setprecision(2)<<r.meanTotalTime<<",";
        out << "\"meanMissed\":"<<r.meanMissed<<",";
        out << "\"meanUtilization\":"<<r.meanUtilization<<",";
        out << "\"meanMigrations\":"<<r.meanMigrations<<",";
        out << "\"score\":"<<r.score<<",";
        out << "\"suitability\":"<<jsonEscape(r.suitability);
        out << "}";
        if (i+1<comp.size()) out<<",";
        out<<"\n";
    }
    out << "  ]\n";
    out << "}\n";
    return out.str();
}

bool BenchmarkExporter::exportManifest(const BenchmarkDataset& dataset, const std::string& outDir, std::string& error) {
    if (!ensureDir(outDir)) { error="cannot create dir "+outDir; return false; }
    std::string path = outDir + "/manifest.json";
    return writeFileAtomic(path, buildManifestJson(dataset), error);
}

bool BenchmarkExporter::exportRaw(const BenchmarkDataset& dataset, const std::string& outDir, std::string& error) {
    if (!ensureDir(outDir + "/raw")) { error="cannot create raw dir"; return false; }
    // Write raw_results.jsonl (each line is a JSON with spec + metrics + raw)
    std::string path = outDir + "/raw_results.json";
    std::ofstream out(path);
    if (!out) { error="cannot write "+path; return false; }
    out << "[\n";
    for (size_t i=0;i<dataset.runs.size();++i){
        auto& r = dataset.runs[i];
        out << "  {\n";
        out << "    \"benchmarkId\": " << jsonEscape(r.spec.benchmarkId) << ",\n";
        out << "    \"workloadId\": " << jsonEscape(r.spec.workloadId) << ",\n";
        out << "    \"workloadHash\": " << jsonEscape(r.spec.workloadHash) << ",\n";
        out << "    \"profile\": " << jsonEscape(r.spec.profile) << ",\n";
        out << "    \"scheduler\": " << jsonEscape(r.spec.scheduler) << ",\n";
        out << "    \"schedulerDisplay\": " << jsonEscape(r.spec.schedulerDisplay) << ",\n";
        out << "    \"cores\": " << r.spec.cores << ",\n";
        out << "    \"seed\": " << r.spec.seed << ",\n";
        out << "    \"repetition\": " << r.spec.repetition << ",\n";
        out << "    \"taskCount\": " << r.spec.taskCount << ",\n";
        out << "    \"valid\": " << (r.valid?"true":"false") << ",\n";
        out << "    \"stale\": " << (r.stale?"true":"false") << ",\n";
        out << "    \"metrics\": {\n";
        out << "      \"totalTime\": " << r.metrics.totalTime << ",\n";
        out << "      \"busyTime\": " << r.metrics.busyTime << ",\n";
        out << "      \"idleTime\": " << r.metrics.idleTime << ",\n";
        out << "      \"capacityUtilization\": " << r.metrics.capacityUtilization << ",\n";
        out << "      \"allCompleted\": " << (r.metrics.allCompleted?"true":"false") << ",\n";
        out << "      \"completedCount\": " << r.metrics.completedCount << ",\n";
        out << "      \"missedDeadlines\": " << r.metrics.missedDeadlines << ",\n";
        out << "      \"metCount\": " << r.metrics.metCount << ",\n";
        out << "      \"contextSwitches\": " << r.metrics.contextSwitches << ",\n";
        out << "      \"preemptions\": " << r.metrics.preemptions << ",\n";
        out << "      \"migrations\": " << r.metrics.migrations << ",\n";
        out << "      \"steals\": " << r.metrics.steals << ",\n";
        out << "      \"queueMode\": " << jsonEscape(r.metrics.queueMode) << ",\n";
        out << "      \"maxReady\": " << r.metrics.maxReady << ",\n";
        out << "      \"successfulEnqueues\": " << r.metrics.successfulEnqueues << ",\n";
        out << "      \"edfStatus\": " << jsonEscape(r.metrics.edfStatus) << ",\n";
        out << "      \"rmStatus\": " << jsonEscape(r.metrics.rmStatus) << ",\n";
        out << "      \"gedfStatus\": " << jsonEscape(r.metrics.gedfStatus) << ",\n";
        out << "      \"feasibility\": " << jsonEscape(r.metrics.feasibility);
        out << ",\n      \"perCore\": [";
        for (size_t ci=0; ci<r.metrics.perCore.size(); ++ci) {
            if (ci) out << ",";
            const auto& core = r.metrics.perCore[ci];
            out << "{\"coreId\":" << core.coreId
                << ",\"busyTime\":" << core.busyTime
                << ",\"idleTime\":" << core.idleTime
                << ",\"utilization\":" << core.utilization << "}";
        }
        out << "]";
        if (r.metrics.derivedThroughput.has_value()) {
            out << ",\n      \"derivedThroughput_DERIVED\": " << *r.metrics.derivedThroughput;
        } else {
            out << ",\n      \"derivedThroughput_DERIVED\": \"NOT_AVAILABLE\"";
        }
        if (r.metrics.derivedSuccessRate.has_value()) {
            out << ",\n      \"derivedSuccessRate_DERIVED\": " << *r.metrics.derivedSuccessRate;
        } else {
            out << ",\n      \"derivedSuccessRate_DERIVED\": \"NOT_AVAILABLE\"";
        }
        out << "\n    },\n";
        out << "    \"softwareVersion\": " << jsonEscape(r.softwareVersion) << ",\n";
        out << "    \"timestamp\": " << jsonEscape(r.timestamp);
        out << "\n  }";
        if (i+1 < dataset.runs.size()) out << ",";
        out << "\n";
        // Also write per-run raw file
        std::string perPath = outDir + "/raw/" + r.spec.workloadId + "_" + r.spec.scheduler + "_c" + std::to_string(r.spec.cores) + "_s" + std::to_string(r.spec.seed) + "_r" + std::to_string(r.spec.repetition) + ".json";
        std::ofstream perOut(perPath);
        if (perOut) {
            perOut << "{\n";
            perOut << "  \"workloadText\": " << jsonEscape(r.spec.workloadText) << ",\n";
            perOut << "  \"scheduler\": " << jsonEscape(r.spec.scheduler) << "\n";
            perOut << "}\n";
        }
    }
    out << "]\n";
    return true;
}

bool BenchmarkExporter::exportSummary(const BenchmarkDataset& dataset, const std::string& outDir, std::string& error) {
    if (!ensureDir(outDir)) { error="cannot create dir"; return false; }
    std::string path = outDir + "/summary.json";
    return writeFileAtomic(path, buildSummaryJson(dataset), error);
}

bool BenchmarkExporter::exportCsv(const BenchmarkDataset& dataset, const std::string& outDir, std::string& error) {
    if (!ensureDir(outDir)) { error="cannot create dir"; return false; }
    std::string path = outDir + "/dataset.csv";
    std::ostringstream csv;
    // Research-friendly CSV header
    csv << "benchmark_id,workload_id,workload_hash,profile,scheduler,scheduler_display,cores,seed,repetition,task_count,total_time,cpu_busy_time,cpu_idle_time,capacity_utilization,all_completed,completed_count,missed_deadlines,met_count,context_switches,preemptions,migrations,steals,queue_mode,max_ready,successful_enqueues,edf_status,rm_status,gedf_status,feasibility,derived_throughput_DERIVED,derived_success_rate_DERIVED,valid,stale,software_version,timestamp\n";
    for (auto& r: dataset.runs) {
        csv << r.spec.benchmarkId << ",";
        csv << r.spec.workloadId << ",";
        csv << r.spec.workloadHash << ",";
        csv << r.spec.profile << ",";
        csv << r.spec.scheduler << ",";
        csv << r.spec.schedulerDisplay << ",";
        csv << r.spec.cores << ",";
        csv << r.spec.seed << ",";
        csv << r.spec.repetition << ",";
        csv << r.spec.taskCount << ",";
        csv << r.metrics.totalTime << ",";
        csv << r.metrics.busyTime << ",";
        csv << r.metrics.idleTime << ",";
        csv << r.metrics.capacityUtilization << ",";
        csv << (r.metrics.allCompleted?"true":"false") << ",";
        csv << r.metrics.completedCount << ",";
        csv << r.metrics.missedDeadlines << ",";
        csv << r.metrics.metCount << ",";
        csv << r.metrics.contextSwitches << ",";
        csv << r.metrics.preemptions << ",";
        csv << r.metrics.migrations << ",";
        csv << r.metrics.steals << ",";
        csv << r.metrics.queueMode << ",";
        csv << r.metrics.maxReady << ",";
        csv << r.metrics.successfulEnqueues << ",";
        csv << r.metrics.edfStatus << ",";
        csv << r.metrics.rmStatus << ",";
        csv << r.metrics.gedfStatus << ",";
        csv << r.metrics.feasibility << ",";
        if (r.metrics.derivedThroughput.has_value()) csv << *r.metrics.derivedThroughput;
        else csv << "NOT_AVAILABLE";
        csv << ",";
        if (r.metrics.derivedSuccessRate.has_value()) csv << *r.metrics.derivedSuccessRate;
        else csv << "NOT_AVAILABLE";
        csv << ",";
        csv << (r.valid?"true":"false") << ",";
        csv << (r.stale?"true":"false") << ",";
        csv << r.softwareVersion << ",";
        csv << r.timestamp;
        csv << "\n";
    }
    return writeFileAtomic(path, csv.str(), error);
}

bool BenchmarkExporter::exportAll(const BenchmarkDataset& dataset, const std::string& outDir, std::string& error) {
    return exportRaw(dataset, outDir, error) &&
           exportSummary(dataset, outDir, error) &&
           exportCsv(dataset, outDir, error) &&
           exportManifest(dataset, outDir, error);
}

} // namespace benchmark
} // namespace ahs
