#include <cmath>
#include <gtest/gtest.h>

#include "src/realtime/RMAnalyzer.h"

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

// n * (2^(1/n) - 1)
double boundFor(std::size_t n) {
    const double count = static_cast<double>(n);
    return count * (std::pow(2.0, 1.0 / count) - 1.0);
}

} // namespace

TEST(RMAnalyzerTest, ClearlySchedulableWorkload) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 1}}),   // 0.1
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 1}}),   // 0.05
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_TRUE(result.schedulable());
    EXPECT_DOUBLE_EQ(result.utilization, 0.15);
    EXPECT_NEAR(result.bound, boundFor(2), 1e-9);
}

TEST(RMAnalyzerTest, ClearlyUnschedulableWorkload) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 6}}),   // 0.6
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 6}}),   // 0.6
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_SCHEDULABLE);
    EXPECT_FALSE(result.schedulable());
    EXPECT_DOUBLE_EQ(result.utilization, 1.2);
}

TEST(RMAnalyzerTest, SingleTaskAtCapacityBoundary) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 10}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    // n = 1 => bound = 1 * (2^1 - 1) = 1.
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(result.utilization, 1.0);
    EXPECT_DOUBLE_EQ(result.bound, 1.0);
}

TEST(RMAnalyzerTest, AboveBoundBelowCapacityNotProven) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 5}}),   // 0.5
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 4}}),   // 0.4
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_PROVEN);
    EXPECT_FALSE(result.schedulable());
    EXPECT_DOUBLE_EQ(result.utilization, 0.9);
    EXPECT_NEAR(result.bound, boundFor(2), 1e-9);
    EXPECT_LT(result.bound, result.utilization);
    EXPECT_LE(result.utilization, kSingleCpuCapacity + kUtilizationTolerance);
}

TEST(RMAnalyzerTest, EqualPeriods) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 2}}),   // 0.2
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 2}}),   // 0.2
        makeTask(3, 0, 10, 10, {{PhaseType::CPU, 2}}),   // 0.2
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(result.utilization, 0.6);
    EXPECT_NEAR(result.bound, boundFor(3), 1e-9);
}

TEST(RMAnalyzerTest, DifferentPeriods) {
    auto workload = makeWorkload({
        makeTask(1, 0, 5, 5, {{PhaseType::CPU, 1}}),     // 0.2
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 2}}),   // 0.2
        makeTask(3, 0, 15, 15, {{PhaseType::CPU, 1}}),   // 1/15
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(result.utilization, 0.2 + 0.2 + 1.0 / 15.0);
}

TEST(RMAnalyzerTest, NonImplicitDeadlinesNotProven) {
    // deadline (8) != period (10): the classical bound does not apply.
    auto workload = makeWorkload(
        {makeTask(1, 0, 8, 10, {{PhaseType::CPU, 1}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_PROVEN);
    EXPECT_FALSE(result.schedulable());
}

TEST(RMAnalyzerTest, NonImplicitDeadlinesOverCapacity) {
    auto workload = makeWorkload({
        makeTask(1, 0, 8, 10, {{PhaseType::CPU, 6}}),    // 0.6
        makeTask(2, 0, 8, 10, {{PhaseType::CPU, 6}}),    // 0.6
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_SCHEDULABLE);
}

TEST(RMAnalyzerTest, InvalidZeroPeriod) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 0, {{PhaseType::CPU, 5}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
    EXPECT_FALSE(result.reason.empty());
}

TEST(RMAnalyzerTest, InvalidZeroDeadline) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 0, 10, {{PhaseType::CPU, 5}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
}

TEST(RMAnalyzerTest, InvalidTaskWithoutCpuWork) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::IO, 5}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
}

TEST(RMAnalyzerTest, EmptyWorkload) {
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(Workload());

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(result.utilization, 0.0);
}

TEST(RMAnalyzerTest, OneTask) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 100, 100, {{PhaseType::CPU, 10}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(result.utilization, 0.1);
}

TEST(RMAnalyzerTest, OrderingIgnoresPriorityField) {
    // The priority field must not influence RM ordering or analysis:
    // RM priority derives from period only, never from task priority.
    Task high(1, 0, 100, 20, 20, 0);  // high priority value, long period
    high.addPhase(PhaseType::CPU, 1);
    Task low(2, 0, 0, 5, 5, 0);       // low priority value, short period
    low.addPhase(PhaseType::CPU, 1);
    Workload workload;
    workload.addTask(high);
    workload.addTask(low);

    RMAnalyzer analyzer;
    const auto order = analyzer.rmPriorityOrdering(workload);
    ASSERT_EQ(order.size(), 2u);
    EXPECT_EQ(order[0], 2);  // period 5 first
    EXPECT_EQ(order[1], 1);  // period 20 second

    const auto result = analyzer.analyze(workload);
    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.utilization, 0.25);  // 1/20 + 1/5
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
}

TEST(RMAnalyzerTest, ShuffledTaskOrderIndependence) {
    // Inserting the same tasks in different orders must not change the
    // analysis result or the RM priority ordering.
    auto first = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 2}}),   // 0.2
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 1}}),   // 0.05
        makeTask(3, 0, 30, 30, {{PhaseType::CPU, 1}}),   // 1/30
    });
    auto shuffled = makeWorkload({
        makeTask(3, 0, 30, 30, {{PhaseType::CPU, 1}}),   // 1/30
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 2}}),   // 0.2
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 1}}),   // 0.05
    });

    RMAnalyzer analyzer;
    const auto result1 = analyzer.analyze(first);
    const auto result2 = analyzer.analyze(shuffled);

    ASSERT_TRUE(result1.valid);
    ASSERT_TRUE(result2.valid);
    EXPECT_EQ(result1.status, result2.status);
    EXPECT_DOUBLE_EQ(result1.utilization, result2.utilization);
    EXPECT_DOUBLE_EQ(result1.bound, result2.bound);
    EXPECT_NEAR(result1.utilization, 0.2 + 0.05 + 1.0 / 30.0, 1e-12);

    const auto order1 = analyzer.rmPriorityOrdering(first);
    const auto order2 = analyzer.rmPriorityOrdering(shuffled);
    ASSERT_EQ(order1.size(), order2.size());
    for (std::size_t i = 0; i < order1.size(); ++i) {
        EXPECT_EQ(order1[i], order2[i]);
    }
}

TEST(RMAnalyzerTest, InvalidNegativePeriod) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, -10, {{PhaseType::CPU, 5}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
    EXPECT_FALSE(result.reason.empty());
}

TEST(RMAnalyzerTest, InvalidNegativeDeadline) {
    auto workload = makeWorkload(
        {makeTask(1, 0, -10, 10, {{PhaseType::CPU, 5}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
    EXPECT_FALSE(result.reason.empty());
}

TEST(RMAnalyzerTest, PriorityOrderingShortestPeriodFirst) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 5, 5, {{PhaseType::CPU, 1}}),
        makeTask(3, 0, 20, 20, {{PhaseType::CPU, 1}}),
    });
    RMAnalyzer analyzer;
    const auto order = analyzer.rmPriorityOrdering(workload);

    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 2);  // period 5
    EXPECT_EQ(order[1], 1);  // period 10
    EXPECT_EQ(order[2], 3);  // period 20
}

TEST(RMAnalyzerTest, PriorityOrderingEqualPeriodsLowestIdFirst) {
    auto workload = makeWorkload({
        makeTask(5, 0, 10, 10, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 1}}),
        makeTask(8, 0, 10, 10, {{PhaseType::CPU, 1}}),
    });
    RMAnalyzer analyzer;
    const auto order = analyzer.rmPriorityOrdering(workload);

    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 2);
    EXPECT_EQ(order[1], 5);
    EXPECT_EQ(order[2], 8);
}

TEST(RMAnalyzerTest, PriorityOrderingEmptyWorkload) {
    RMAnalyzer analyzer;
    EXPECT_TRUE(analyzer.rmPriorityOrdering(Workload()).empty());
}

TEST(RMAnalyzerTest, DeterministicRepeatedAnalysis) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),
    });
    RMAnalyzer analyzer;

    const auto first = analyzer.analyze(workload);
    const auto second = analyzer.analyze(workload);

    EXPECT_EQ(first.status, second.status);
    EXPECT_DOUBLE_EQ(first.utilization, second.utilization);
    EXPECT_DOUBLE_EQ(first.bound, second.bound);
    EXPECT_EQ(first.reason, second.reason);
}

TEST(RMAnalyzerTest, LargeValuesNoOverflow) {
    Workload workload;
    Task task(1, 0, 0, 2000000000, 2000000000, 0);
    for (int i = 0; i < 5; ++i) {
        task.addPhase(PhaseType::CPU, 500000000);
    }
    workload.addTask(task);

    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.utilization, 1.25);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_SCHEDULABLE);
}

TEST(RMAnalyzerTest, ManyTasks) {
    Workload workload;
    for (int i = 1; i <= 50; ++i) {
        workload.addTask(
            makeTask(i, 0, 100, 100, {{PhaseType::CPU, 1}}));
    }
    RMAnalyzer analyzer;
    const auto result = analyzer.analyze(workload);

    ASSERT_TRUE(result.valid);
    // U = 0.5 is below the 50-task bound (~0.697), so schedulable.
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(result.utilization, 0.5);
}
