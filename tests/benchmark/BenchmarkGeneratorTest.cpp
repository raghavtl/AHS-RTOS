#include <gtest/gtest.h>
#include "../../src/benchmark/WorkloadGenerator.h"
#include "../../src/benchmark/BenchmarkProfile.h"
#include "../../src/benchmark/BenchmarkConfig.h"

using namespace ahs::benchmark;

TEST(BenchmarkGeneratorTest, DeterministicSameSeed) {
    auto t1 = WorkloadGenerator::generateForProfile("balanced", 5, 42);
    auto t2 = WorkloadGenerator::generateForProfile("balanced", 5, 42);
    ASSERT_EQ(t1.size(), t2.size());
    for (size_t i=0;i<t1.size();++i){
        EXPECT_EQ(t1[i].id, t2[i].id);
        EXPECT_EQ(t1[i].arrival, t2[i].arrival);
        EXPECT_EQ(t1[i].phases, t2[i].phases);
    }
    std::string s1 = WorkloadGenerator::toFileText(t1);
    std::string s2 = WorkloadGenerator::toFileText(t2);
    EXPECT_EQ(s1,s2);
    EXPECT_EQ(WorkloadGenerator::fileHash(s1), WorkloadGenerator::fileHash(s2));
}

TEST(BenchmarkGeneratorTest, DifferentSeedProducesDifferent) {
    auto t1 = WorkloadGenerator::generateForProfile("balanced", 5, 42);
    auto t2 = WorkloadGenerator::generateForProfile("balanced", 5, 43);
    std::string s1 = WorkloadGenerator::toFileText(t1);
    std::string s2 = WorkloadGenerator::toFileText(t2);
    EXPECT_NE(s1,s2);
}

TEST(BenchmarkGeneratorTest, AllProfilesGeneratable) {
    for (auto& id : profileIds()) {
        auto tasks = WorkloadGenerator::generateForProfile(id, 5, 42);
        EXPECT_FALSE(tasks.empty()) << "profile " << id;
        EXPECT_NO_THROW(WorkloadGenerator::validateOrThrow(tasks));
        std::string text = WorkloadGenerator::toFileText(tasks);
        EXPECT_FALSE(text.empty());
        EXPECT_TRUE(text.find("TASK 1") != std::string::npos);
    }
}

TEST(BenchmarkGeneratorTest, ProfilesIncludeRequired) {
    std::vector<std::string> required = {"cpu-bound","io-bound","balanced","deadline-sensitive","low-utilization","medium-utilization","high-utilization","overloaded","staggered-arrival","bursty","multicore-balanced","multicore-imbalanced","mixed"};
    for (auto& r: required) {
        EXPECT_TRUE(WorkloadGenerator::isValidProfile(r)) << r;
    }
}

TEST(BenchmarkGeneratorTest, InvalidConfigThrows) {
    GenConfig cfg;
    cfg.taskCount = 0;
    EXPECT_THROW(WorkloadGenerator::generate(cfg), std::invalid_argument);
    cfg.taskCount = 5; cfg.ioFraction = 1.0;
    EXPECT_THROW(WorkloadGenerator::generate(cfg), std::invalid_argument);
}

TEST(BenchmarkGeneratorTest, FileTextFormat) {
    auto tasks = WorkloadGenerator::generateForProfile("cpu-bound", 3, 7);
    std::string text = WorkloadGenerator::toFileText(tasks);
    EXPECT_TRUE(text.find("arrival=")!=std::string::npos);
    EXPECT_TRUE(text.find("phases=")!=std::string::npos);
}

TEST(BenchmarkGeneratorTest, TaskCountConfigurable) {
    for (int n : {1,3,5,10}) {
        auto tasks = WorkloadGenerator::generateForProfile("balanced", n, 42);
        EXPECT_EQ((int)tasks.size(), n);
    }
}

TEST(BenchmarkGeneratorTest, UtilizationTargetConfigurable) {
    auto tLow = WorkloadGenerator::generateForProfile("low-utilization", 5, 42);
    auto tHigh = WorkloadGenerator::generateForProfile("high-utilization", 5, 42);
    // High util should have larger total CPU per period? Check total wcet larger
    int sumLow=0, sumHigh=0;
    for (auto& t: tLow) sumLow+=t.wcet;
    for (auto& t: tHigh) sumHigh+=t.wcet;
    EXPECT_GT(sumHigh, sumLow);
}

TEST(BenchmarkGeneratorTest, WorkloadIdReproducible) {
    auto tasks = WorkloadGenerator::generateForProfile("balanced", 5, 42);
    std::string id1 = WorkloadGenerator::workloadId(tasks, 42);
    std::string id2 = WorkloadGenerator::workloadId(tasks, 42);
    EXPECT_EQ(id1,id2);
    std::string id3 = WorkloadGenerator::workloadId(tasks, 43);
    EXPECT_NE(id1,id3);
}

TEST(BenchmarkGeneratorTest, WorkloadMetadataMatchesGeneratedTasks) {
    auto cpuTasks = WorkloadGenerator::generateForProfile("cpu-bound", 6, 42);
    auto cpuMeta = WorkloadGenerator::workloadMetadata(cpuTasks);
    EXPECT_FALSE(cpuMeta.realTime);
    EXPECT_FALSE(cpuMeta.periodic);
    EXPECT_EQ(cpuMeta.utilization, 0.0);
    EXPECT_EQ(cpuMeta.ioDemand, 0);

    auto ioTasks = WorkloadGenerator::generateForProfile("io-bound", 6, 42);
    auto ioMeta = WorkloadGenerator::workloadMetadata(ioTasks);
    EXPECT_FALSE(ioMeta.realTime);
    EXPECT_FALSE(ioMeta.periodic);
    EXPECT_GT(ioMeta.ioDemand, 0);
    EXPECT_EQ(ioMeta.utilization, 0.0);

    auto overloaded = WorkloadGenerator::generateForProfile("overloaded", 6, 42);
    auto overloadMeta = WorkloadGenerator::workloadMetadata(overloaded);
    EXPECT_TRUE(overloadMeta.realTime);
    EXPECT_TRUE(overloadMeta.periodic);
    EXPECT_GT(overloadMeta.utilization, 1.0);
}

TEST(BenchmarkGeneratorTest, CanonicalStringContainsActualBenchmarkId) {
    BenchmarkConfig cfg;
    cfg.benchmarkId = "BM-123456";
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"edf"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 6;
    cfg.repetitions = 1;
    auto canonical = cfg.canonicalString();
    EXPECT_NE(canonical.find("benchmarkId=BM-123456"), std::string::npos);
}
