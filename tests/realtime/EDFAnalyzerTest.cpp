#include <gtest/gtest.h>

#include "src/realtime/EDFAnalyzer.h"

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

TEST(EDFAnalyzerTest, UtilizationBelowOne) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 2}}),   // 0.2
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),   // 0.1
        makeTask(3, 0, 10, 10, {{PhaseType::CPU, 1}}),   // 0.1
    });
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_TRUE(result.schedulable());
    EXPECT_DOUBLE_EQ(result.utilization, 0.4);
}

TEST(EDFAnalyzerTest, UtilizationEqualToOne) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 5}}),   // 0.5
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 5}}),   // 0.5
    });
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(result.utilization, 1.0);
}

TEST(EDFAnalyzerTest, UtilizationAboveOne) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 6}}),   // 0.6
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 5}}),   // 0.5
    });
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_SCHEDULABLE);
    EXPECT_FALSE(result.schedulable());
    EXPECT_DOUBLE_EQ(result.utilization, 1.1);
}

TEST(EDFAnalyzerTest, DifferentDeadlinesImplicitStill) {
    // deadline == period for both, with different values.
    auto workload = makeWorkload({
        makeTask(1, 0, 5, 5, {{PhaseType::CPU, 1}}),     // 0.2
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),   // 0.1
    });
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(result.utilization, 0.3);
}

TEST(EDFAnalyzerTest, EqualDeadlinesAndPeriods) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 3}}),   // 0.3
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 3}}),   // 0.3
    });
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(result.utilization, 0.6);
}

TEST(EDFAnalyzerTest, NonImplicitDeadlinesBelowOneNotProven) {
    // deadline (5) != period (10): U <= 1 is necessary but not sufficient.
    auto workload = makeWorkload(
        {makeTask(1, 0, 5, 10, {{PhaseType::CPU, 2}})});
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_PROVEN);
    EXPECT_FALSE(result.schedulable());
    EXPECT_DOUBLE_EQ(result.utilization, 0.2);
}

TEST(EDFAnalyzerTest, NonImplicitDeadlinesAboveOneNotSchedulable) {
    auto workload = makeWorkload({
        makeTask(1, 0, 5, 10, {{PhaseType::CPU, 8}}),    // 0.8
        makeTask(2, 0, 5, 10, {{PhaseType::CPU, 8}}),    // 0.8
    });
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_SCHEDULABLE);
}

TEST(EDFAnalyzerTest, EmptyWorkload) {
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(Workload());

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(result.utilization, 0.0);
}

TEST(EDFAnalyzerTest, InvalidZeroPeriod) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 0, {{PhaseType::CPU, 5}})});
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
    EXPECT_FALSE(result.reason.empty());
}

TEST(EDFAnalyzerTest, InvalidZeroDeadline) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 0, 10, {{PhaseType::CPU, 5}})});
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
}

TEST(EDFAnalyzerTest, InvalidTaskWithoutCpuWork) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::IO, 5}})});
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
}

TEST(EDFAnalyzerTest, ArbitraryDeadlineOverPeriodNotProven) {
    // deadline (15) > period (10): arbitrary-deadline model is not covered
    // by the implicit-deadline EDF test.
    auto workload = makeWorkload(
        {makeTask(1, 0, 15, 10, {{PhaseType::CPU, 2}})});
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_PROVEN);
    EXPECT_DOUBLE_EQ(result.utilization, 0.2);
}

TEST(EDFAnalyzerTest, ShuffledTaskOrderIndependence) {
    auto first = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 2}}),   // 0.2
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),   // 0.1
        makeTask(3, 0, 30, 30, {{PhaseType::CPU, 1}}),   // 1/30
    });
    auto shuffled = makeWorkload({
        makeTask(3, 0, 30, 30, {{PhaseType::CPU, 1}}),   // 1/30
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),   // 0.1
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 2}}),   // 0.2
    });

    EDFAnalyzer analyzer;
    const auto result1 = analyzer.analyze(first);
    const auto result2 = analyzer.analyze(shuffled);

    ASSERT_TRUE(result1.valid);
    ASSERT_TRUE(result2.valid);
    EXPECT_EQ(result1.status, result2.status);
    EXPECT_DOUBLE_EQ(result1.utilization, result2.utilization);
    EXPECT_NEAR(result1.utilization, 0.2 + 0.1 + 1.0 / 30.0, 1e-12);
}

TEST(EDFAnalyzerTest, ArbitraryTaskIds) {
    auto workload = makeWorkload({
        makeTask(10, 0, 10, 10, {{PhaseType::CPU, 2}}),  // 0.2
        makeTask(3, 0, 10, 10, {{PhaseType::CPU, 4}}),   // 0.4
        makeTask(7, 0, 10, 10, {{PhaseType::CPU, 1}}),   // 0.1
    });
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.utilization, 0.7);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
}

TEST(EDFAnalyzerTest, InvalidNegativePeriod) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, -10, {{PhaseType::CPU, 5}})});
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
    EXPECT_FALSE(result.reason.empty());
}

TEST(EDFAnalyzerTest, InvalidNegativeDeadline) {
    auto workload = makeWorkload(
        {makeTask(1, 0, -10, 10, {{PhaseType::CPU, 5}})});
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
    EXPECT_FALSE(result.reason.empty());
}

TEST(EDFAnalyzerTest, DeterministicRepeatedAnalysis) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),
    });
    EDFAnalyzer analyzer;

    const auto first = analyzer.analyze(workload);
    const auto second = analyzer.analyze(workload);

    EXPECT_EQ(first.status, second.status);
    EXPECT_DOUBLE_EQ(first.utilization, second.utilization);
    EXPECT_EQ(first.reason, second.reason);
}

TEST(EDFAnalyzerTest, LargeValuesNoOverflow) {
    Workload workload;
    Task task(1, 0, 0, 2000000000, 2000000000, 0);
    for (int i = 0; i < 5; ++i) {
        task.addPhase(PhaseType::CPU, 500000000);
    }
    workload.addTask(task);

    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.utilization, 1.25);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_SCHEDULABLE);
}

TEST(EDFAnalyzerTest, ManyTasks) {
    Workload workload;
    for (int i = 1; i <= 20; ++i) {
        workload.addTask(
            makeTask(i, 0, 100, 100, {{PhaseType::CPU, 4}}));
    }
    EDFAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.utilization, 0.8);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
}
