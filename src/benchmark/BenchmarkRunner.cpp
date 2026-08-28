#include "BenchmarkRunner.h"
#include "WorkloadGenerator.h"
#include "BenchmarkMetrics.h"
#include "BenchmarkValidator.h"
#include "BenchmarkProfile.h"
#include "../application/ExperimentService.h"
#include "../application/ExperimentRequest.h"
#include "../application/SchedulerNames.h"
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <filesystem>
#include <random>

namespace ahs {
namespace benchmark {

using namespace ahs::app;

static std::string nowTimestamp() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::ostringstream oss;
    oss << std::put_time(std::gmtime(&t), "%Y-%m-%dT%H:%M:%SZ");
    return oss.str();
}

static std::string generateBenchmarkId() {
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    std::ostringstream oss;
    oss << "BM-" << ms;
    return oss.str();
}

bool BenchmarkRunner::validateConfig(const BenchmarkConfig& cfg, std::string& error) {
    return cfg.validate(error);
}

static std::string normalizePublicScheduler(const std::string& id) {
    if (id=="phase13" || id=="phase14" || id=="phase15") return "hybrid";
    if (id=="phase16" || id=="phase17") return "gedf";
    if (id=="g-edf" || id=="global-edf") return "gedf";
    return id;
}

BenchmarkRunResult BenchmarkRunner::runOne(const BenchmarkConfig& config,
                                           const std::string& profile,
                                           const std::string& scheduler,
                                           int cores,
                                           int seed,
                                           int repetition,
                                           const std::string& benchmarkId) {
    std::string publicSched = normalizePublicScheduler(scheduler);
    BenchmarkRunResult result;
    result.spec.benchmarkId = benchmarkId;
    result.spec.profile = profile;
    result.spec.scheduler = publicSched;
    result.spec.schedulerDisplay = ahs::app::schedulerDisplayName(publicSched);
    result.spec.cores = cores;
    result.spec.seed = seed;
    result.spec.repetition = repetition;
    result.spec.taskCount = config.taskCount;
    result.softwareVersion = "1.0.0";
    result.benchmarkToolVersion = "22";
    result.timestamp = nowTimestamp();
    // Generate workload
    try {
        // Determine actual task count: profile may override? Use config taskCount
        double utilOverride = config.utilizationTarget;
        auto tasks = WorkloadGenerator::generateForProfile(profile, config.taskCount, seed + repetition, utilOverride);
        // For reproducibility across repetitions with same seed, we vary seed+rep to produce distinct workloads per rep while keeping deterministic
        // But spec says same config+seed -> same workload, so repetitions with same seed should produce same workload? Actually matrix includes seed x repetition; repetition should rerun same workload multiple times, not generate new seed.
        // Correction: repetition should reuse same seed workload, not seed+rep. So we should generate with base seed only, ignoring repetition for generation.
        // Let's regenerate with exact seed for workload identity
        if (config.repetitions >1) {
            // For repetition dimension, workload should be identical across reps (same seed/profile)
            tasks = WorkloadGenerator::generateForProfile(profile, config.taskCount, seed, utilOverride);
        }
        result.spec.workloadText = WorkloadGenerator::toFileText(tasks);
        result.spec.workloadHash = WorkloadGenerator::fileHash(result.spec.workloadText);
        result.spec.workloadId = WorkloadGenerator::workloadId(tasks, seed);
        result.spec.taskCount = (int)tasks.size();
        // Validate workload
        WorkloadGenerator::validateOrThrow(tasks);
        // Build ExperimentRequest (internal API may require phase17 for gedf)
        ExperimentRequest req;
        req.scheduler = ahs::app::apiSchedulerId(publicSched);
        req.coreCount = cores;
        // Inline tasks
        for (auto& gt : tasks) {
            TaskSpec ts;
            ts.id = gt.id;
            ts.arrival = gt.arrival;
            ts.priority = gt.priority;
            ts.deadline = gt.deadline;
            ts.period = gt.period;
            ts.wcet = gt.wcet;
            for (auto& ph: gt.phases) {
                PhaseSpec ps; ps.type = ph.first; ps.duration = ph.second;
                ts.phases.push_back(ps);
            }
            req.workload.tasks.push_back(ts);
        }
        // Run through real engine
        ExperimentService service;
        auto expResult = service.run(req);
        result.rawResult = expResult;
        // Extract metrics
        result.metrics = extractMetrics(expResult);
        computeDerived(result.metrics, result.spec.taskCount);
        // Determine valid
        if (expResult.status == ExperimentResult::Status::SUCCESS) {
            auto issues = BenchmarkValidator::validate(result);
            result.issues = issues;
            result.valid = issues.empty();
            result.evaluable = result.valid && !result.metrics.executionSkipped;
        } else {
            result.valid = false;
            for (auto& e: expResult.errors) result.issues.push_back(e.message);
        }
        // Stale protection: config hash
        result.configHash = BenchmarkValidator::configHash(config);
        // Check stale by recomputing hash of workload text? Already workloadHash is hash, stale if mismatch with regenerated? Since we just generated, not stale.
        result.stale = false;
    } catch (const std::exception& ex) {
        result.valid = false;
        result.issues.push_back(std::string("exception: ")+ex.what());
        result.metrics.executionSkipped = true;
        result.metrics.skipReason = ex.what();
    }
    return result;
}

BenchmarkDataset BenchmarkRunner::run(const BenchmarkConfig& config, std::string& error) {
    BenchmarkDataset dataset;
    std::string cfgError;
    if (!validateConfig(config, cfgError)) {
        error = "invalid benchmark config: "+cfgError;
        return dataset;
    }
    dataset.config = config;
    std::string benchId = config.benchmarkId;
    if (benchId.empty()) benchId = generateBenchmarkId();
    dataset.config.benchmarkId = benchId;
    dataset.benchmarkId = benchId;
    dataset.generatedAt = nowTimestamp();
    dataset.softwareVersion = "1.0.0";
    auto profiles = config.effectiveProfiles();
    auto schedulers = config.effectiveSchedulers();
    auto cores = config.effectiveCores();
    auto seeds = config.effectiveSeeds();
    for (auto& profile : profiles) {
        for (auto& sched : schedulers) {
            for (int core : cores) {
                for (int seed : seeds) {
                    for (int rep=0; rep<config.repetitions; ++rep) {
                        auto run = runOne(config, profile, sched, core, seed, rep, benchId);
                        dataset.runs.push_back(std::move(run));
                    }
                }
            }
        }
    }
    return dataset;
}

} // namespace benchmark
} // namespace ahs
