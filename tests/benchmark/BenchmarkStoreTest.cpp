#include <gtest/gtest.h>
#include "../../src/benchmark/BenchmarkStore.h"
#include "../../src/benchmark/BenchmarkRunner.h"
#include "../../src/benchmark/BenchmarkConfig.h"
#include <filesystem>

using namespace ahs::benchmark;

class BenchmarkStoreTest : public ::testing::Test {
protected:
    void SetUp() override {
        base = "benchmark_results_test_store_" + std::to_string(::testing::UnitTest::GetInstance()->random_seed());
        // clean up
        std::filesystem::remove_all(base);
    }
    void TearDown() override {
        std::filesystem::remove_all(base);
    }
    std::string base;
};

TEST_F(BenchmarkStoreTest, StoreAndList) {
    BenchmarkStore store(base);
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    cfg.benchmarkId = "STORE-TEST-1";
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    std::string storeErr;
    ASSERT_TRUE(store.store(ds, storeErr)) << storeErr;
    EXPECT_TRUE(store.exists("STORE-TEST-1"));
    auto ids = store.listIds();
    ASSERT_EQ(ids.size(), 1u);
    EXPECT_EQ(ids[0], "STORE-TEST-1");
    auto manifest = store.loadManifest("STORE-TEST-1");
    ASSERT_TRUE(manifest.has_value());
    EXPECT_NE(manifest->find("benchmarkId"), std::string::npos);
    EXPECT_FALSE(store.isCorrupted("STORE-TEST-1"));
}

TEST_F(BenchmarkStoreTest, RegeneratesWithStoredUtilizationOverride) {
    BenchmarkStore store(base);
    BenchmarkConfig config;
    config.profiles = {"low-utilization"};
    config.schedulers = {"fcfs"};
    config.cores = {1};
    config.seeds = {42};
    config.taskCount = 3;
    config.utilizationTarget = 0.731234567;
    config.benchmarkId = "OVERRIDE";
    std::string error;
    const auto dataset = BenchmarkRunner::run(config, error);
    ASSERT_TRUE(error.empty()) << error;
    ASSERT_TRUE(store.store(dataset, error)) << error;
    EXPECT_FALSE(store.isStale(config.benchmarkId, error)) << error;
}

TEST_F(BenchmarkStoreTest, IsCorruptedDetectsMissing) {
    BenchmarkStore store(base);
    EXPECT_TRUE(store.isCorrupted("NONEXISTENT"));
    EXPECT_FALSE(store.exists("NONEXISTENT"));
    auto ids = store.listIds();
    EXPECT_TRUE(ids.empty());
}

TEST_F(BenchmarkStoreTest, PersistenceWritesAllArtifacts) {
    BenchmarkStore store(base);
    BenchmarkConfig cfg;
    cfg.profiles = {"cpu-bound"};
    cfg.schedulers = {"edf","gedf"};
    cfg.cores = {1,2};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    cfg.benchmarkId = "STORE-ARTIFACTS";
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    std::string se;
    ASSERT_TRUE(store.store(ds, se));
    EXPECT_TRUE(store.loadSummary("STORE-ARTIFACTS").has_value());
    EXPECT_TRUE(store.loadRaw("STORE-ARTIFACTS").has_value());
    EXPECT_TRUE(store.loadCsv("STORE-ARTIFACTS").has_value());
    auto csv = store.loadCsv("STORE-ARTIFACTS");
    ASSERT_TRUE(csv.has_value());
    EXPECT_NE(csv->find("benchmark_id"), std::string::npos);
    EXPECT_NE(csv->find("total_time"), std::string::npos);
}

TEST_F(BenchmarkStoreTest, DeterministicDataset) {
    BenchmarkStore store1(base + "_1");
    BenchmarkStore store2(base + "_2");
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs"};
    cfg.cores = {2};
    cfg.seeds = {99};
    cfg.taskCount = 4;
    cfg.benchmarkId = "DETERMINISM-A";
    std::string err;
    auto ds1 = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    auto ds2 = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    // Same config+seed should produce same workload hash
    ASSERT_EQ(ds1.runs.size(), 1u);
    ASSERT_EQ(ds2.runs.size(), 1u);
    EXPECT_EQ(ds1.runs[0].spec.workloadHash, ds2.runs[0].spec.workloadHash);
    EXPECT_EQ(ds1.runs[0].metrics.totalTime, ds2.runs[0].metrics.totalTime);
    std::filesystem::remove_all(base+"_1");
    std::filesystem::remove_all(base+"_2");
}

TEST_F(BenchmarkStoreTest, PathSanitization) {
    BenchmarkStore store(base);
    EXPECT_EQ(store.pathFor("BM-123_abc"), base + "/BM-123_abc");
    // Traversal should be sanitized to underscores
    std::string p = store.pathFor("../evil");
    EXPECT_EQ(p.find(".."), std::string::npos);
}
