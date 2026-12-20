#include <gtest/gtest.h>
#include "../../src/benchmark/BenchmarkValidator.h"
#include "../../src/benchmark/BenchmarkRunner.h"

using namespace ahs::benchmark;

TEST(BenchmarkValidatorTest, ValidRunPasses) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"edf"};
    cfg.cores = {2};
    cfg.seeds = {42};
    cfg.taskCount = 4;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    ASSERT_EQ(ds.runs.size(),1u);
    auto issues = BenchmarkValidator::validate(ds.runs[0]);
    EXPECT_TRUE(issues.empty());
    auto dsIssues = BenchmarkValidator::validateDataset(ds);
    EXPECT_TRUE(dsIssues.empty());
}

TEST(BenchmarkValidatorTest, StaleDetection) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    auto run = ds.runs[0];
    bool stale = BenchmarkValidator::isStale(run, "differenthash123");
    EXPECT_TRUE(stale);
    bool notStale = BenchmarkValidator::isStale(run, run.spec.workloadHash);
    EXPECT_FALSE(notStale);
}

TEST(BenchmarkValidatorTest, MissingMetricsMarkedNotAvailable) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"edf"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    // For single-core, gedfStatus should be NOT_AVAILABLE (since not phase17)
    EXPECT_EQ(ds.runs[0].metrics.gedfStatus, "NOT_AVAILABLE");
    // edfStatus should be available
    EXPECT_NE(ds.runs[0].metrics.edfStatus, "NOT_AVAILABLE");
}

TEST(BenchmarkValidatorTest, DerivedMetricsFromAuthoritative) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    auto& m = ds.runs[0].metrics;
    EXPECT_TRUE(m.derivedThroughput.has_value());
    EXPECT_FALSE(m.derivedSuccessRate.has_value());
    EXPECT_EQ(m.metCount + m.missedDeadlines, 0);
    // derived should equal authoritative computation
    double expectedThroughput = (double)m.completedCount / (double)m.totalTime;
    EXPECT_NEAR(*m.derivedThroughput, expectedThroughput, 1e-9);
}

TEST(BenchmarkValidatorTest, DeadlineSuccessUsesAssessedTasks) {
    BenchmarkConfig config;
    config.profiles = {"low-utilization"};
    config.schedulers = {"fcfs"};
    config.cores = {1};
    config.seeds = {42};
    config.taskCount = 3;
    std::string error;
    const auto dataset = BenchmarkRunner::run(config, error);
    ASSERT_TRUE(error.empty()) << error;
    ASSERT_EQ(dataset.runs.size(), 1u);
    const auto& metrics = dataset.runs[0].metrics;
    const int assessed = metrics.metCount + metrics.missedDeadlines;
    ASSERT_GT(assessed, 0);
    ASSERT_TRUE(metrics.derivedSuccessRate.has_value());
    EXPECT_DOUBLE_EQ(*metrics.derivedSuccessRate, static_cast<double>(metrics.metCount) / assessed);
}

TEST(BenchmarkValidatorTest, InvalidConfigRejected) {
    BenchmarkConfig cfg;
    cfg.taskCount = -1;
    std::string err;
    EXPECT_FALSE(cfg.validate(err));
}

TEST(BenchmarkValidatorTest, DatasetDuplicateDetection) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    cfg.repetitions = 2;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    // Duplicate by manually duplicating run
    BenchmarkDataset dup = ds;
    dup.runs.push_back(ds.runs[0]);
    auto issues = BenchmarkValidator::validateDataset(dup);
    bool foundDup=false;
    for (auto& iss: issues) if (iss.find("duplicate")!=std::string::npos) foundDup=true;
    EXPECT_TRUE(foundDup);
}
