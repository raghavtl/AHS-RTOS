#include <gtest/gtest.h>
#include <sstream>
#include "../../src/api/ApiJson.h"
#include "../../src/application/adapters/ResultAdapter.h"
#include "../../src/benchmark/BenchmarkExporter.h"
#include "../../src/benchmark/BenchmarkReproducibility.h"
#include "../../src/benchmark/BenchmarkRunner.h"
#include "../../src/reproducibility/ExperimentCanonical.h"

using namespace ahs::benchmark;

TEST(BenchmarkReproducibilityTest, TwoFailedExecutionsNeverPass) {
    const auto report = BenchmarkReproducibility::verify(BenchmarkConfig{}, "balanced", "unknown", 1, 42);
    EXPECT_FALSE(report.passed);
    EXPECT_EQ(report.engineDeterministic, "FAIL");
}

TEST(BenchmarkReproducibilityTest, SavedMetricsMustMatchRerunEvenWithMatchingDigest) {
    using namespace ahs::api;
    const auto run = BenchmarkRunner::runOne(BenchmarkConfig{}, "balanced", "phase15", 2, 42, 1, "TEST");
    ASSERT_TRUE(run.evaluable);
    ASSERT_TRUE(run.rawResult.has_value());
    JsonValue cell = JsonValue::makeObject();
    cell.put("workloadText", JsonValue::makeString(run.spec.workloadText));
    cell.put("workloadHash", JsonValue::makeString(run.spec.workloadHash));
    cell.put("scheduler", JsonValue::makeString(run.spec.scheduler));
    cell.put("cores", JsonValue::makeInteger(run.spec.cores));
    cell.put("valid", JsonValue::makeBoolean(true));
    cell.put("stale", JsonValue::makeBoolean(false));
    std::ostringstream output;
    ASSERT_TRUE(ahs::app::ResultAdapter{}.writePhase18Json(*run.rawResult, output));
    JsonValue canonical, metrics;
    JsonParseError error;
    ASSERT_TRUE(parseJson(output.str(), canonical, error));
    ASSERT_TRUE(parseJson(BenchmarkExporter::buildMetricsJson(run.metrics), metrics, error));
    cell.put("canonicalResultV1", canonical);
    const auto setMetrics = [&] {
        cell.put("metrics", metrics);
        cell.put("metricsHashV1", JsonValue::makeString(
            ahs::reproducibility::ExperimentCanonical::hash(metrics.serialize())));
    };
    setMetrics();
    ASSERT_TRUE(BenchmarkReproducibility::replaySaved(cell).passed);
    metrics.put("totalTime", JsonValue::makeInteger(run.metrics.totalTime + 1));
    setMetrics();
    EXPECT_FALSE(BenchmarkReproducibility::replaySaved(cell).passed);
}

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
