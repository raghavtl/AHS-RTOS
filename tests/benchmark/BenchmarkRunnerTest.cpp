#include <gtest/gtest.h>
#include "../../src/benchmark/BenchmarkRunner.h"
#include "../../src/benchmark/BenchmarkConfig.h"

using namespace ahs::benchmark;

TEST(BenchmarkRunnerTest, SingleExperimentRunsThroughRealEngine) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    cfg.repetitions = 1;
    std::string err;
    EXPECT_TRUE(cfg.validate(err)) << err;
    BenchmarkDataset ds = BenchmarkRunner::run(cfg, err);
    EXPECT_TRUE(err.empty()) << err;
    ASSERT_EQ(ds.runs.size(), 1u);
    auto& run = ds.runs[0];
    EXPECT_TRUE(run.valid) << run.issues[0] ;
    EXPECT_FALSE(run.metrics.executionSkipped);
    EXPECT_GT(run.metrics.totalTime, 0);
    EXPECT_GT(run.metrics.busyTime, 0);
    EXPECT_FALSE(run.stale);
    EXPECT_FALSE(run.spec.workloadHash.empty());
    EXPECT_EQ(run.spec.profile, "balanced");
    EXPECT_EQ(run.spec.scheduler, "fcfs");
    EXPECT_EQ(run.spec.cores, 1);
    EXPECT_EQ(run.spec.taskCount, 3);
}

TEST(BenchmarkRunnerTest, SchedulerMatrix) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs","sjf","edf","rm"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    EXPECT_EQ(ds.runs.size(), 4u);
    for (auto& r: ds.runs) EXPECT_TRUE(r.valid);
    // Check all schedulers present
    std::set<std::string> scheds;
    for (auto& r: ds.runs) scheds.insert(r.spec.scheduler);
    EXPECT_EQ(scheds.size(), 4u);
}

TEST(BenchmarkRunnerTest, CoreMatrix) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"edf"};
    cfg.cores = {1,2,4};
    cfg.seeds = {42};
    cfg.taskCount = 4;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    EXPECT_EQ(ds.runs.size(), 3u);
    std::set<int> cores;
    for (auto& r: ds.runs) cores.insert(r.spec.cores);
    EXPECT_EQ(cores.size(), 3u);
    for (auto& r: ds.runs) EXPECT_TRUE(r.valid);
}

TEST(BenchmarkRunnerTest, Repetitions) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.repetitions = 3;
    cfg.taskCount = 3;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    EXPECT_EQ(ds.runs.size(), 3u);
    // Repetitions with same seed produce identical workload hash (since repetition reuses same seed)
    EXPECT_EQ(ds.runs[0].spec.workloadHash, ds.runs[1].spec.workloadHash);
    EXPECT_EQ(ds.runs[0].spec.workloadHash, ds.runs[2].spec.workloadHash);
}

TEST(BenchmarkRunnerTest, SeedReproducibilityMatrix) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"edf"};
    cfg.cores = {1};
    cfg.seeds = {42,43};
    cfg.taskCount = 3;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    EXPECT_EQ(ds.runs.size(), 2u);
    EXPECT_NE(ds.runs[0].spec.workloadHash, ds.runs[1].spec.workloadHash);
}

TEST(BenchmarkRunnerTest, WorkloadSeedMatrixProducesValidMetrics) {
    BenchmarkConfig cfg;
    cfg.profiles = {"cpu-bound","io-bound"};
    cfg.schedulers = {"fcfs","edf"};
    cfg.cores = {1,2};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    EXPECT_EQ(ds.runs.size(), 8u);
    for (auto& r: ds.runs) {
        EXPECT_TRUE(r.valid);
        EXPECT_FALSE(r.metrics.executionSkipped);
        EXPECT_GE(r.metrics.missedDeadlines, 0);
        EXPECT_GE(r.metrics.migrations, 0);
        EXPECT_GE(r.metrics.steals, 0);
        EXPECT_GE(r.metrics.contextSwitches, 0);
    }
}

TEST(BenchmarkRunnerTest, InvalidConfigRejected) {
    BenchmarkConfig cfg;
    cfg.profiles = {"unknown-profile"};
    cfg.schedulers = {"fcfs"};
    cfg.cores = {1};
    cfg.seeds = {42};
    std::string err;
    EXPECT_FALSE(cfg.validate(err));
    auto ds = BenchmarkRunner::run(cfg, err);
    EXPECT_FALSE(err.empty());
}

TEST(BenchmarkRunnerTest, GEdFOnMultiCore) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"gedf"};
    cfg.cores = {2};
    cfg.seeds = {42};
    cfg.taskCount = 4;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    ASSERT_EQ(ds.runs.size(), 1u);
    EXPECT_TRUE(ds.runs[0].valid);
    EXPECT_EQ(ds.runs[0].spec.schedulerDisplay, "G-EDF");
}
