#include <gtest/gtest.h>

#include "src/realtime/UtilizationAnalyzer.h"

using namespace ahs;

namespace {

Task makeTask(int id, int arrival, int deadline, int period,
              std::initializer_list<std::pair<PhaseType, int>> phases) {
    Task task(id, arrival, 0, deadline, period, 0);
    for (const auto& [type, duration] : phases) {
        task.addPhase(type, duration);
    }
    return task;
}

Workload makeWorkload(std::initializer_list<Task> tasks) {
    Workload workload;
    for (const auto& task : tasks) {
        workload.addTask(task);
    }
    return workload;
}

} // namespace

TEST(UtilizationAnalyzerTest, EmptyWorkload) {
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(Workload());

    EXPECT_TRUE(result.valid);
    EXPECT_EQ(result.taskCount, 0u);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.0);
    EXPECT_DOUBLE_EQ(result.capacity, kSingleCpuCapacity);
    EXPECT_FALSE(result.exceedsCapacity);
    EXPECT_TRUE(result.perTask.empty());
}

TEST(UtilizationAnalyzerTest, SingleTask) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}})});
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    ASSERT_EQ(result.taskCount, 1u);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.4);
    ASSERT_EQ(result.perTask.size(), 1u);
    EXPECT_EQ(result.perTask[0].taskId, 1);
    EXPECT_DOUBLE_EQ(result.perTask[0].utilization, 0.4);
    EXPECT_FALSE(result.exceedsCapacity);
}

TEST(UtilizationAnalyzerTest, MultipleTasks) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}}),   // 0.4
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 3}}),   // 0.3
        makeTask(3, 0, 20, 20, {{PhaseType::CPU, 4}}),   // 0.2
    });
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.9);
    EXPECT_FALSE(result.exceedsCapacity);
}

TEST(UtilizationAnalyzerTest, ExactUtilizationValues) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 1}})});
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.1);
}

TEST(UtilizationAnalyzerTest, IoPhasesExcluded) {
    auto workload = makeWorkload({
        // CPU 3 of total 8 -> 0.3, not 0.8.
        makeTask(1, 0, 10, 10,
                 {{PhaseType::CPU, 3}, {PhaseType::IO, 5}}),
        // CPU 4 of total 7 -> 0.2.
        makeTask(2, 0, 20, 20,
                 {{PhaseType::CPU, 2}, {PhaseType::IO, 1}, {PhaseType::CPU, 2}}),
    });
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.5);
    EXPECT_DOUBLE_EQ(result.perTask[0].utilization, 0.3);
    EXPECT_DOUBLE_EQ(result.perTask[1].utilization, 0.2);
}

TEST(UtilizationAnalyzerTest, UnderCapacity) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 3}}),
    });
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.7);
    EXPECT_FALSE(result.exceedsCapacity);
}

TEST(UtilizationAnalyzerTest, AtCapacity) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 5, 5, {{PhaseType::CPU, 5}})});
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_DOUBLE_EQ(result.totalUtilization, 1.0);
    EXPECT_FALSE(result.exceedsCapacity);
}

TEST(UtilizationAnalyzerTest, OverCapacity) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 5}}),
    });
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_DOUBLE_EQ(result.totalUtilization, 1.1);
    EXPECT_TRUE(result.exceedsCapacity);
}

TEST(UtilizationAnalyzerTest, CustomCapacityNotHardCoded) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 6}})});
    UtilizationAnalyzer analyzer(0.5);
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.capacity, 0.5);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.6);
    EXPECT_TRUE(result.exceedsCapacity);
}

TEST(UtilizationAnalyzerTest, CustomCapacityNotExceeded) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}})});
    UtilizationAnalyzer analyzer(0.5);
    const auto result = analyzer.analyze(workload);

    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.4);
    EXPECT_FALSE(result.exceedsCapacity);
}

TEST(UtilizationAnalyzerTest, InvalidNegativeCapacity) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}})});
    UtilizationAnalyzer analyzer(-1.0);
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
    EXPECT_TRUE(result.perTask.empty());
}

TEST(UtilizationAnalyzerTest, InvalidZeroCapacity) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}})});
    UtilizationAnalyzer analyzer(0.0);
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(UtilizationAnalyzerTest, VerySmallUtilizationValues) {
    // 1ms CPU per 1,000,000ms period -> 1e-6 utilization each.
    auto workload = makeWorkload({
        makeTask(1, 0, 1000000, 1000000, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 1000000, 1000000, {{PhaseType::CPU, 1}}),
    });
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 2e-6);
    EXPECT_FALSE(result.exceedsCapacity);
}

TEST(UtilizationAnalyzerTest, InvalidZeroPeriod) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 0, {{PhaseType::CPU, 5}})});
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
    EXPECT_TRUE(result.perTask.empty());
}

TEST(UtilizationAnalyzerTest, InvalidZeroDeadline) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 0, 10, {{PhaseType::CPU, 5}})});
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(UtilizationAnalyzerTest, InvalidNegativePeriod) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, -10, {{PhaseType::CPU, 5}})});
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(UtilizationAnalyzerTest, InvalidNegativeDeadline) {
    auto workload = makeWorkload(
        {makeTask(1, 0, -10, 10, {{PhaseType::CPU, 5}})});
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(UtilizationAnalyzerTest, InvalidTaskWithoutCpuWork) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::IO, 5}})});
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(UtilizationAnalyzerTest, InvalidTaskDoesNotAffectLaterTasks) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 0, 10, {{PhaseType::CPU, 5}}),  // invalid
    });
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    // Validation precedes any utilization computation.
    EXPECT_TRUE(result.perTask.empty());
}

TEST(UtilizationAnalyzerTest, NonSequentialTaskIds) {
    auto workload = makeWorkload({
        makeTask(10, 0, 10, 10, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, 20, 20, {{PhaseType::CPU, 4}}),
        makeTask(7, 0, 5, 5, {{PhaseType::CPU, 1}}),
    });
    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.2 + 0.2 + 0.2);
    ASSERT_EQ(result.perTask.size(), 3u);
    EXPECT_EQ(result.perTask[0].taskId, 10);
    EXPECT_EQ(result.perTask[1].taskId, 3);
    EXPECT_EQ(result.perTask[2].taskId, 7);
}

TEST(UtilizationAnalyzerTest, LargeValuesNoOverflow) {
    Workload workload;
    Task task(1, 0, 0, 2000000000, 2000000000, 0);
    // Sum of CPU phases exceeds the int range; long long summation is safe.
    for (int i = 0; i < 5; ++i) {
        task.addPhase(PhaseType::CPU, 500000000);
    }
    workload.addTask(task);

    UtilizationAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(cpuExecutionRequirement(task), 2500000000LL);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 1.25);
    EXPECT_TRUE(result.exceedsCapacity);
}

TEST(UtilizationAnalyzerTest, DeterministicRepeatedAnalysis) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 4}}),
        makeTask(3, 0, 5, 5, {{PhaseType::CPU, 1}}),
    });
    UtilizationAnalyzer analyzer;

    const auto first = analyzer.analyze(workload);
    const auto second = analyzer.analyze(workload);

    EXPECT_DOUBLE_EQ(first.totalUtilization, second.totalUtilization);
    EXPECT_EQ(first.exceedsCapacity, second.exceedsCapacity);
    ASSERT_EQ(first.perTask.size(), second.perTask.size());
    for (std::size_t i = 0; i < first.perTask.size(); ++i) {
        EXPECT_EQ(first.perTask[i].taskId, second.perTask[i].taskId);
        EXPECT_DOUBLE_EQ(first.perTask[i].utilization,
                         second.perTask[i].utilization);
    }
}
