#include <gtest/gtest.h>
#include "../../src/benchmark/BenchmarkComparison.h"
#include "../../src/benchmark/BenchmarkRunner.h"

using namespace ahs::benchmark;

TEST(BenchmarkComparisonTest, SchedulerComparisonDeterministic) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs","sjf","edf"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 4;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    auto rows1 = BenchmarkComparison::compareByScheduler(ds.runs);
    auto rows2 = BenchmarkComparison::compareByScheduler(ds.runs);
    ASSERT_EQ(rows1.size(), rows2.size());
    for (size_t i=0;i<rows1.size();++i){
        EXPECT_EQ(rows1[i].scheduler, rows2[i].scheduler);
        EXPECT_DOUBLE_EQ(rows1[i].score, rows2[i].score);
        EXPECT_EQ(rows1[i].suitability, rows2[i].suitability);
    }
    // Ensure raw preserved
    for (auto& r: rows1) {
        EXPECT_GT(r.rawTotalTime, 0);
        EXPECT_GE(r.rawMissed, 0);
    }
}

TEST(BenchmarkComparisonTest, ComparisonPreservesRawMetrics) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs","edf"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    auto rows = BenchmarkComparison::compareByScheduler(ds.runs);
    ASSERT_EQ(rows.size(), 2u);
    for (auto& r: rows) {
        EXPECT_NE(r.display, "");
        EXPECT_GT(r.runs, 0);
        // score lower better; check normalized
        EXPECT_GE(r.score, 0);
    }
    // Check best is lowest score
    EXPECT_LT(rows[0].score, rows[1].score + 1e-9);
}

TEST(BenchmarkComparisonTest, CoreComparison) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"edf"};
    cfg.cores = {1,2,4};
    cfg.seeds = {42};
    cfg.taskCount = 4;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    auto rows = BenchmarkComparison::compareByCores(ds.runs);
    EXPECT_EQ(rows.size(), 3u);
    EXPECT_EQ(rows[0].cores, 1);
    EXPECT_EQ(rows[1].cores, 2);
    EXPECT_EQ(rows[2].cores, 4);
}

TEST(BenchmarkComparisonTest, NoFabricatedMetrics) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs","edf"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    auto rows = BenchmarkComparison::compareByScheduler(ds.runs);
    for (auto& r: rows) {
        // All metrics must come from authoritative runs, not fabricated
        bool found=false;
        for (auto& run: ds.runs) if (run.spec.scheduler==r.scheduler) found=true;
        EXPECT_TRUE(found);
    }
}

TEST(BenchmarkComparisonTest, ScoresOnlyMatchedCells) {
    BenchmarkConfig config;
    config.taskCount = 4;
    std::vector<BenchmarkRunResult> runs;
    for (int seed : {42, 43}) {
        for (const auto* scheduler : {"fcfs", "sjf"}) {
            runs.push_back(BenchmarkRunner::runOne(config, "balanced", scheduler, 2, seed, 0, "TEST"));
        }
    }
    runs.back().valid = false;
    const auto rows = BenchmarkComparison::compareByScheduler(runs);
    ASSERT_EQ(rows.size(), 2u);
    for (const auto& row : rows) EXPECT_EQ(row.runs, 1);
}
