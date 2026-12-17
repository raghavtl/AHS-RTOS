#include <gtest/gtest.h>

#include "src/realtime/EDFAnalyzer.h"
#include "src/realtime/GlobalSchedulabilityAnalyzer.h"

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

TEST(GlobalSchedulabilityAnalyzerTest, EmptyWorkloadTriviallySchedulable) {
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(Workload(), 2);

    EXPECT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(result.utilization, 0.0);
    EXPECT_DOUBLE_EQ(result.bound, 0.0);
}

TEST(GlobalSchedulabilityAnalyzerTest, ZeroProcessorsInvalidInput) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}})});
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 0);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
    EXPECT_EQ(result.reason, "core count must be positive");
}

TEST(GlobalSchedulabilityAnalyzerTest, InvalidTaskRejected) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 0, 10, {{PhaseType::CPU, 4}}),  // deadline zero
    });
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 2);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
    EXPECT_EQ(result.reason, "task 2 is invalid: deadline must be positive");
}

TEST(GlobalSchedulabilityAnalyzerTest, ZeroPeriodRejected) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 0, 0, {{PhaseType::CPU, 4}})});
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 2);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
    EXPECT_EQ(result.reason, "task 1 is invalid: deadline must be positive");
}

TEST(GlobalSchedulabilityAnalyzerTest, IoOnlyTaskRejected) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::IO, 4}})});
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 2);

    EXPECT_FALSE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::INVALID_INPUT);
    EXPECT_EQ(result.reason,
              "task 1 is invalid: task has no CPU execution requirement");
}

TEST(GlobalSchedulabilityAnalyzerTest, CapacityBoundSchedulable) {
    // u = 0.25, 0.25, 0.5 on m = 2: U = 1.0, u_max = 0.5,
    // bound = 2 - 0.5 = 1.5 -> U <= bound -> SCHEDULABLE.
    auto workload = makeWorkload({
        makeTask(1, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(3, 0, 2, 2, {{PhaseType::CPU, 1}}),
    });
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 2);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.utilization, 1.0);
    EXPECT_DOUBLE_EQ(result.bound, 1.5);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
}

TEST(GlobalSchedulabilityAnalyzerTest, SingleTaskCannotUseTwoCoresAtOnce) {
    const auto workload = makeWorkload({makeTask(1, 0, 10, 10, {{PhaseType::CPU, 11}})});
    const auto result = GlobalSchedulabilityAnalyzer{}.analyze(workload, 2);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_SCHEDULABLE);
    EXPECT_LT(result.utilization, 2);
}

TEST(GlobalSchedulabilityAnalyzerTest, MinimumSuspendingPathCanExceedDeadline) {
    const auto workload = makeWorkload({makeTask(1, 0, 10, 10,
        {{PhaseType::CPU, 1}, {PhaseType::IO, 10}, {PhaseType::CPU, 1}})});
    const auto result = GlobalSchedulabilityAnalyzer{}.analyze(workload, 2);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_SCHEDULABLE);
    EXPECT_LT(result.utilization, result.bound);
}

TEST(GlobalSchedulabilityAnalyzerTest, NecessaryConditionViolated) {
    // u = 0.8 per task, U = 2.4 > m = 2 -> NOT_SCHEDULABLE.
    auto workload = makeWorkload({
        makeTask(1, 0, 5, 5, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 5, 5, {{PhaseType::CPU, 4}}),
        makeTask(3, 0, 5, 5, {{PhaseType::CPU, 4}}),
    });
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 2);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.utilization, 2.4);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_SCHEDULABLE);
}

TEST(GlobalSchedulabilityAnalyzerTest, ManyTasksAggregateOverload) {
    // 21 tasks of u = 0.1 on m = 2: U = 2.1 > 2 -> NOT_SCHEDULABLE.
    Workload workload;
    for (int i = 1; i <= 21; ++i) {
        workload.addTask(
            makeTask(i, 0, 10, 10, {{PhaseType::CPU, 1}}));
    }
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 2);

    ASSERT_TRUE(result.valid);
    EXPECT_NEAR(result.utilization, 2.1, 1e-9);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_SCHEDULABLE);
}

TEST(GlobalSchedulabilityAnalyzerTest, BoundExceededNotProven) {
    // u = 0.9, 0.9, 0.15 on m = 2: U = 1.95 <= 2 but u_max = 0.9 and
    // bound = 2 - 0.9 = 1.1 -> U > bound -> NOT_PROVEN.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 9}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 9}}),
        makeTask(3, 0, 20, 20, {{PhaseType::CPU, 3}}),
    });
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 2);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.utilization, 1.95);
    EXPECT_DOUBLE_EQ(result.bound, 1.1);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_PROVEN);
}

TEST(GlobalSchedulabilityAnalyzerTest, UtilizationExactlyAtBoundSchedulable) {
    // u1 = 0.5, u2 = 0.75 on m = 2: U = 1.25, u_max = 0.75,
    // bound = 2 - 0.75 = 1.25 -> U == bound -> SCHEDULABLE.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 5}}),
        makeTask(2, 0, 8, 8, {{PhaseType::CPU, 6}}),
    });
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 2);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.utilization, 1.25);
    EXPECT_DOUBLE_EQ(result.bound, 1.25);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
}

TEST(GlobalSchedulabilityAnalyzerTest, NonImplicitDeadlinesNotProven) {
    // Constrained deadlines (D < T), U = 1.2 <= m = 2: the capacity bound
    // does not apply, so the verdict is NOT_PROVEN, not SCHEDULABLE.
    auto workload = makeWorkload({
        makeTask(1, 0, 4, 5, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 4, 5, {{PhaseType::CPU, 3}}),
    });
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 2);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.utilization, 1.2);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_PROVEN);
}

TEST(GlobalSchedulabilityAnalyzerTest, NonImplicitNecessaryViolationNotSchedulable) {
    // Constrained deadlines and U = 2.4 > m = 2: the necessary condition
    // still proves NOT_SCHEDULABLE for any deadline model.
    auto workload = makeWorkload({
        makeTask(1, 0, 4, 5, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 4, 5, {{PhaseType::CPU, 6}}),
    });
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 2);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::NOT_SCHEDULABLE);
}

TEST(GlobalSchedulabilityAnalyzerTest, CapacityBoundValue) {
    // m = 4, u_max = 0.4: bound = 4 - 3 * 0.4 = 2.8.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 4}}),
    });
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 4);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.bound, 2.8);
    EXPECT_DOUBLE_EQ(result.utilization, 0.8);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
}

TEST(GlobalSchedulabilityAnalyzerTest, MaximumProcessorCount) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}})});
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 64);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
}

TEST(GlobalSchedulabilityAnalyzerTest, SingleProcessorMatchesEdfuls) {
    // G-EDF on one processor is exactly EDF; verdicts must agree with the
    // single-CPU EDF analyzer for the same workload.
    GlobalSchedulabilityAnalyzer globalAnalyzer;
    ahs::EDFAnalyzer edfAnalyzer;

    struct Case {
        Workload workload;
        SchedulabilityStatus globalStatus;
        SchedulabilityStatus edfStatus;
    };

    const std::vector<Case> cases = {
        // u = 0.6 -> SCHEDULABLE under both tests.
        {makeWorkload({
             makeTask(1, 0, 5, 5, {{PhaseType::CPU, 3}}),
         }),
         SchedulabilityStatus::SCHEDULABLE, SchedulabilityStatus::SCHEDULABLE},
        // U = 1.2 (two tasks of u = 0.6) -> NOT_SCHEDULABLE.
        {makeWorkload({
             makeTask(1, 0, 5, 5, {{PhaseType::CPU, 3}}),
             makeTask(2, 0, 5, 5, {{PhaseType::CPU, 3}}),
         }),
         SchedulabilityStatus::NOT_SCHEDULABLE,
         SchedulabilityStatus::NOT_SCHEDULABLE},
        // Non-implicit deadlines, U = 0.6 -> NOT_PROVEN under both tests.
        {makeWorkload({
             makeTask(1, 0, 4, 5, {{PhaseType::CPU, 3}}),
         }),
         SchedulabilityStatus::NOT_PROVEN, SchedulabilityStatus::NOT_PROVEN},
        // Empty workload -> SCHEDULABLE under both tests.
        {Workload(), SchedulabilityStatus::SCHEDULABLE,
         SchedulabilityStatus::SCHEDULABLE},
    };

    for (const auto& tc : cases) {
        const auto global = globalAnalyzer.analyze(tc.workload, 1);
        const auto edf = edfAnalyzer.analyze(tc.workload);
        EXPECT_EQ(global.status, tc.globalStatus);
        EXPECT_EQ(edf.status, tc.edfStatus);
    }
}

TEST(GlobalSchedulabilityAnalyzerTest, DeterministicAcrossRuns) {
    auto workload = makeWorkload({
        makeTask(1, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(3, 0, 2, 2, {{PhaseType::CPU, 1}}),
    });
    GlobalSchedulabilityAnalyzer analyzer;

    const auto first = analyzer.analyze(workload, 2);
    const auto second = analyzer.analyze(workload, 2);

    EXPECT_EQ(first.status, second.status);
    EXPECT_DOUBLE_EQ(first.utilization, second.utilization);
    EXPECT_DOUBLE_EQ(first.bound, second.bound);
    EXPECT_EQ(first.reason, second.reason);
}

TEST(GlobalSchedulabilityAnalyzerTest, UtilizationConsistencyWithTasks) {
    // Per-task utilizations must sum to the reported total.
    auto workload = makeWorkload({
        makeTask(1, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 6, 6, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, 8, 8, {{PhaseType::CPU, 3}}),
    });
    GlobalSchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, 3);

    ASSERT_TRUE(result.valid);
    EXPECT_DOUBLE_EQ(result.utilization,
                     1.0 / 4.0 + 2.0 / 6.0 + 3.0 / 8.0);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
}
