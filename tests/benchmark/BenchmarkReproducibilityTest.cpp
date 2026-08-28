#include <gtest/gtest.h>
#include "../../src/benchmark/BenchmarkReproducibility.h"
#include "../../src/benchmark/BenchmarkRunner.h"

using namespace ahs::benchmark;

TEST(BenchmarkReproducibilityTest, SameConfigSameHash) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"edf"};
    cfg.cores = {2};
    cfg.seeds = {42};
    cfg.taskCount = 5;
    auto rep = BenchmarkReproducibility::verify(cfg, "balanced", "edf", 2, 42);
    EXPECT_EQ(rep.workloadIdentical, "PASS");
    EXPECT_EQ(rep.engineDeterministic, "PASS");
    EXPECT_EQ(rep.overall, "PASS");
    EXPECT_TRUE(rep.passed);
    EXPECT_EQ(rep.workloadHash1, rep.workloadHash2);
    EXPECT_EQ(rep.metricsHash1, rep.metricsHash2);
}

TEST(BenchmarkReproducibilityTest, DeterministicWorkloadGeneration) {
    BenchmarkConfig cfg;
    cfg.profiles = {"cpu-bound"};
    cfg.taskCount = 5;
    auto rep1 = BenchmarkReproducibility::verify(cfg, "cpu-bound", "fcfs", 1, 99);
    auto rep2 = BenchmarkReproducibility::verify(cfg, "cpu-bound", "fcfs", 1, 99);
    EXPECT_EQ(rep1.workloadHash1, rep2.workloadHash1);
    EXPECT_EQ(rep1.overall, "PASS");
    EXPECT_EQ(rep2.overall, "PASS");
}

TEST(BenchmarkReproducibilityTest, DifferentSeedDifferentHash) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.taskCount = 5;
    auto rep1 = BenchmarkReproducibility::verify(cfg, "balanced", "edf", 1, 42);
    auto rep2 = BenchmarkReproducibility::verify(cfg, "balanced", "edf", 1, 43);
    EXPECT_NE(rep1.workloadHash1, rep2.workloadHash1);
}

TEST(BenchmarkReproducibilityTest, EngineDeterministicAcrossRuns) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    std::string err;
    auto run1 = BenchmarkRunner::runOne(cfg, "balanced", "fcfs", 1, 42, 0, "TEST");
    auto run2 = BenchmarkRunner::runOne(cfg, "balanced", "fcfs", 1, 42, 0, "TEST");
    EXPECT_EQ(run1.metrics.totalTime, run2.metrics.totalTime);
    EXPECT_EQ(run1.metrics.busyTime, run2.metrics.busyTime);
    EXPECT_EQ(run1.metrics.missedDeadlines, run2.metrics.missedDeadlines);
    EXPECT_EQ(run1.spec.workloadHash, run2.spec.workloadHash);
}
