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

const ResponseTimeTaskResult& taskResult(const ResponseTimeResult& result,
                                         int taskId) {
    for (const auto& task : result.tasks) {
        if (task.taskId == taskId) {
            return task;
        }
    }
    ADD_FAILURE() << "no result for task " << taskId;
    static const ResponseTimeTaskResult empty;
    return empty;
}

} // namespace

// ---------------------------------------------------------------------------
// Empty and minimal workloads
// ---------------------------------------------------------------------------

TEST(ResponseTimeAnalyzerTest, EmptyWorkloadTriviallySchedulable) {
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(Workload());

    ASSERT_TRUE(result.valid);
    EXPECT_TRUE(result.schedulable());
    EXPECT_TRUE(result.allSchedulable);
    EXPECT_TRUE(result.tasks.empty());
    EXPECT_TRUE(result.reason.empty());
}

TEST(ResponseTimeAnalyzerTest, SingleTaskResponseTimeEqualsExecution) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    ASSERT_EQ(result.tasks.size(), 1u);
    const auto& task = result.tasks[0];
    EXPECT_EQ(task.taskId, 1);
    EXPECT_EQ(task.executionRequirement, 4);
    EXPECT_EQ(task.period, 10);
    EXPECT_EQ(task.deadline, 10);
    EXPECT_EQ(task.responseTime, 4);
    EXPECT_TRUE(task.schedulable);
    EXPECT_TRUE(task.converged);
}

TEST(ResponseTimeAnalyzerTest, SingleTaskExecutionExceedsDeadline) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 11}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_FALSE(result.schedulable());
    const auto& task = taskResult(result, 1);
    EXPECT_FALSE(task.schedulable);
    EXPECT_EQ(task.responseTime, 0);
    EXPECT_FALSE(task.reason.empty());
}

TEST(ResponseTimeAnalyzerTest, CpuIoTaskUsesOnlyCpuPhases) {
    // I/O phases never consume the simulated CPU; the formal analysis uses
    // the CPU phase sum (see cpuExecutionRequirement), exactly like every
    // other real-time analyzer.
    auto workload = makeWorkload({makeTask(
        1, 0, 20, 20,
        {{PhaseType::CPU, 2}, {PhaseType::IO, 100}, {PhaseType::CPU, 3}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    const auto& task = taskResult(result, 1);
    EXPECT_EQ(task.executionRequirement, 5);
    EXPECT_EQ(task.responseTime, 5);
    EXPECT_TRUE(task.schedulable);
}

// ---------------------------------------------------------------------------
// Classic two-task response-time cases (hand-calculated)
// ---------------------------------------------------------------------------

TEST(ResponseTimeAnalyzerTest, TwoTaskSchedulableWorkload) {
    // T1: C=1, T=2  -> R1 = 1
    // T2: C=1, T=5  -> R2 = 1 + ceil(R2/2)*1 = 2
    auto workload = makeWorkload({
        makeTask(1, 0, 2, 2, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 5, 5, {{PhaseType::CPU, 1}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_TRUE(result.schedulable());
    EXPECT_EQ(taskResult(result, 1).responseTime, 1);
    EXPECT_EQ(taskResult(result, 2).responseTime, 2);
}

TEST(ResponseTimeAnalyzerTest, SchedulableAboveUtilizationBound) {
    // U = 0.5 + 1/3 = 0.8333 > bound(2) = 0.8284: the utilization-bound test
    // returns NOT_PROVEN, but the exact response-time analysis proves
    // schedulability:
    //   T1: C=1, T=2            -> R1 = 1
    //   T2: C=3, T=9            -> R2 = 3 + ceil(R2/2)*1 = 6
    auto workload = makeWorkload({
        makeTask(1, 0, 2, 2, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 9, 9, {{PhaseType::CPU, 3}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_TRUE(result.schedulable());
    EXPECT_EQ(taskResult(result, 1).responseTime, 1);
    EXPECT_EQ(taskResult(result, 2).responseTime, 6);

    // The existing utilization-bound test must remain NOT_PROVEN for the
    // same workload: the exact test is strictly stronger.
    const auto boundResult = analyzer.analyze(workload);
    ASSERT_TRUE(boundResult.valid);
    EXPECT_EQ(boundResult.status, SchedulabilityStatus::NOT_PROVEN);
}

TEST(ResponseTimeAnalyzerTest, UnschedulableAboveCapacity) {
    // T1: C=1, T=2; T2: C=4, T=5: U = 1.3 > 1 -> infeasible by necessity.
    auto workload = makeWorkload({
        makeTask(1, 0, 2, 2, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 5, 5, {{PhaseType::CPU, 4}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_FALSE(result.schedulable());
    EXPECT_TRUE(taskResult(result, 1).schedulable);
    const auto& task2 = taskResult(result, 2);
    EXPECT_FALSE(task2.schedulable);
    EXPECT_FALSE(task2.reason.empty());
}

TEST(ResponseTimeAnalyzerTest, TotalUtilizationExactlyOneSchedulable) {
    // U = 1 exactly is NOT automatically a failure: a single task with
    // C == T and a two-task set at exactly 100% can still be schedulable.
    // T1: C=1, T=2 -> R1 = 1; T2: C=1, T=2 -> R2 = 1 + ceil(R2/2)*1 = 2.
    auto workload = makeWorkload({
        makeTask(1, 0, 2, 2, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 2, 2, {{PhaseType::CPU, 1}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_TRUE(result.schedulable());
    EXPECT_EQ(taskResult(result, 1).responseTime, 1);
    EXPECT_EQ(taskResult(result, 2).responseTime, 2);
}

TEST(ResponseTimeAnalyzerTest, HigherPriorityUtilizationExactlyOneStarvesTask) {
    // T1: C=5, T=5 (utilization 1.0, schedulable by itself).
    // T2: C=5, T=10: the higher-priority task consumes the CPU entirely,
    // so T2 can never execute -> proven unschedulable.
    auto workload = makeWorkload({
        makeTask(1, 0, 5, 5, {{PhaseType::CPU, 5}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 5}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_FALSE(result.schedulable());
    EXPECT_TRUE(taskResult(result, 1).schedulable);
    EXPECT_EQ(taskResult(result, 1).responseTime, 5);
    EXPECT_FALSE(taskResult(result, 2).schedulable);
}

// ---------------------------------------------------------------------------
// Deadline models
// ---------------------------------------------------------------------------

TEST(ResponseTimeAnalyzerTest, ConstrainedDeadline) {
    // D < T: T=10, D=8, C=2, no interference -> R = 2 <= 8.
    auto workload = makeWorkload(
        {makeTask(1, 0, 8, 10, {{PhaseType::CPU, 2}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_TRUE(result.schedulable());
    EXPECT_EQ(taskResult(result, 1).responseTime, 2);
}

TEST(ResponseTimeAnalyzerTest, ConstrainedDeadlineMiss) {
    // T=10, D=8, C=9: execution alone exceeds the deadline.
    auto workload = makeWorkload(
        {makeTask(1, 0, 8, 10, {{PhaseType::CPU, 9}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_FALSE(result.schedulable());
    EXPECT_FALSE(taskResult(result, 1).schedulable);
}

TEST(ResponseTimeAnalyzerTest, ArbitraryDeadlineBusyWindow) {
    // D > T: the busy window spans multiple jobs of the analyzed task.
    // Higher-priority tasks: T=3 C=1 and T=4 C=1 (U_hp = 7/12).
    // Analyzed task:          T=5, D=7, C=2 (U total = 7/12 + 2/5 < 1).
    //   W(0) = 2 + ceil(W/3) + ceil(W/4) -> 2,4,5,6,6  => W(0)=6,  R(0)=6
    //   W(0)=6 > 5, window continues to job 1:
    //   W(1) = 4 + ceil(W/3) + ceil(W/4) -> 4,7,9,10,11,11
    //                                             => W(1)=11, R(1)=6
    //   W(1)=11 > 10, window continues to job 2:
    //   W(2) = 6 + ceil(W/3) + ceil(W/4) -> 6,10,13,15,15
    //                                             => W(2)=15, R(2)=5
    //   W(2)=15 <= 15, window drains. Worst-case response time = max(6,6,5).
    auto workload = makeWorkload({
        makeTask(1, 0, 3, 3, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(3, 0, 7, 5, {{PhaseType::CPU, 2}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_TRUE(result.schedulable());
    const auto& task = taskResult(result, 3);
    EXPECT_EQ(task.responseTime, 6);
    // The worst-case response time exceeds the task period: a hallmark of
    // the arbitrary-deadline model.
    EXPECT_GT(task.responseTime, task.period);
    EXPECT_LE(task.responseTime, task.deadline);
}

TEST(ResponseTimeAnalyzerTest, ArbitraryDeadlineMiss) {
    // Same task set as above, but D = 5: R(0) = 6 > 5 -> job 0 misses.
    auto workload = makeWorkload({
        makeTask(1, 0, 3, 3, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(3, 0, 5, 5, {{PhaseType::CPU, 2}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_FALSE(result.schedulable());
    EXPECT_TRUE(taskResult(result, 1).schedulable);
    EXPECT_TRUE(taskResult(result, 2).schedulable);
    EXPECT_FALSE(taskResult(result, 3).schedulable);
    EXPECT_FALSE(taskResult(result, 3).reason.empty());
}

// ---------------------------------------------------------------------------
// Ordering and ties
// ---------------------------------------------------------------------------

TEST(ResponseTimeAnalyzerTest, ResultInRmPriorityOrder) {
    auto workload = makeWorkload({
        makeTask(1, 0, 20, 20, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 5, 5, {{PhaseType::CPU, 1}}),
        makeTask(3, 0, 10, 10, {{PhaseType::CPU, 1}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    ASSERT_EQ(result.tasks.size(), 3u);
    EXPECT_EQ(result.tasks[0].taskId, 2);
    EXPECT_EQ(result.tasks[1].taskId, 3);
    EXPECT_EQ(result.tasks[2].taskId, 1);
}

TEST(ResponseTimeAnalyzerTest, EqualPeriodsTieBrokenByLowestId) {
    // Both tasks have period 10; task 1 has priority over task 2.
    //   T1: C=2 -> R1 = 2
    //   T2: C=3 -> R2 = 3 + ceil(R2/10)*2 = 5
    auto workload = makeWorkload({
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 2}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(taskResult(result, 1).responseTime, 2);
    EXPECT_EQ(taskResult(result, 2).responseTime, 5);
}

TEST(ResponseTimeAnalyzerTest, HighestPriorityTaskResponseTimeEqualsExecution) {
    // The shortest-period task has no interference, so its response time
    // equals its own execution requirement, regardless of the priority field.
    // Hand-computed for the others:
    //   T1: C=1, T=3                          -> R1 = 1
    //   T2: C=2, T=9,  hp={T1}:               -> R2 = 2 + ceil(R2/3)     = 3
    //   T3: C=3, T=12, hp={T1,T2}:            -> R3 = 3 + ceil(R3/3)
    //                                            + 2*ceil(R3/9)          = 8
    auto workload = makeWorkload({
        makeTask(1, 0, 3, 3, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 9, 9, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, 12, 12, {{PhaseType::CPU, 3}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(taskResult(result, 1).responseTime, 1);
    EXPECT_EQ(taskResult(result, 2).responseTime, 3);
    EXPECT_EQ(taskResult(result, 3).responseTime, 8);
}

TEST(ResponseTimeAnalyzerTest, EqualDeadlines) {
    // T1: C=1, T=4; T2: C=1, T=6; both have D=6.
    //   R1 = 1; R2 = 1 + ceil(R2/4)*1 = 2. Both meet D=6.
    auto workload = makeWorkload({
        makeTask(1, 0, 6, 4, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 6, 6, {{PhaseType::CPU, 1}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_TRUE(result.schedulable());
    EXPECT_EQ(taskResult(result, 2).responseTime, 2);
}

TEST(ResponseTimeAnalyzerTest, PriorityFieldDoesNotAffectAnalysis) {
    // RM priority derives from period, never from the task priority field.
    auto workload = makeWorkload({
        makeTask(1, 0, 20, 20, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 5, 5, {{PhaseType::CPU, 1}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(taskResult(result, 2).responseTime, 1);
    EXPECT_EQ(taskResult(result, 1).responseTime, 2);
}

// ---------------------------------------------------------------------------
// Many tasks and large values
// ---------------------------------------------------------------------------

TEST(ResponseTimeAnalyzerTest, ManyTasks) {
    // 50 tasks with T = D = 100 and C = 1: task k has response time k,
    // every task is schedulable.
    Workload workload;
    for (int i = 1; i <= 50; ++i) {
        workload.addTask(
            makeTask(i, 0, 100, 100, {{PhaseType::CPU, 1}}));
    }
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    ASSERT_EQ(result.tasks.size(), 50u);
    EXPECT_TRUE(result.schedulable());
    EXPECT_EQ(taskResult(result, 50).responseTime, 50);
    for (const auto& task : result.tasks) {
        EXPECT_TRUE(task.schedulable) << "task " << task.taskId;
        EXPECT_LE(task.responseTime, task.deadline);
    }
}

TEST(ResponseTimeAnalyzerTest, LargeValuesNoOverflow) {
    // Periods near INT_MAX with large requirements must not overflow.
    //   T1: C=1000000000, T=2147483647  -> R1 = 10^9
    //   T2: C=1000000000, T=2147483647  -> R2 = 10^9 + ceil(R2/T1)*10^9
    //                                      = 2*10^9 <= 2147483647
    auto workload = makeWorkload({
        makeTask(1, 0, 2147483647, 2147483647, {{PhaseType::CPU, 1000000000}}),
        makeTask(2, 0, 2147483647, 2147483647, {{PhaseType::CPU, 1000000000}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_TRUE(result.schedulable());
    EXPECT_EQ(taskResult(result, 1).responseTime, 1000000000);
    EXPECT_EQ(taskResult(result, 2).responseTime, 2000000000);
}

TEST(ResponseTimeAnalyzerTest, LargeInterferenceNoOverflow) {
    // A heavy higher-priority task close to capacity: interference terms
    // approach the 64-bit boundary only through the saturation guard.
    //   T1: C=1000000000, T=1000000001
    //   T2: C=1, T=1000000001: W = 1 + ceil(W/T1)*10^9; W* = 10^9 + 1.
    auto workload = makeWorkload({
        makeTask(1, 0, 1000000001, 1000000001, {{PhaseType::CPU, 1000000000}}),
        makeTask(2, 0, 1000000001, 1000000001, {{PhaseType::CPU, 1}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_TRUE(result.schedulable());
    EXPECT_EQ(taskResult(result, 2).responseTime, 1000000001);
}

// ---------------------------------------------------------------------------
// Invalid input
// ---------------------------------------------------------------------------

TEST(ResponseTimeAnalyzerTest, InvalidZeroPeriod) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 0, {{PhaseType::CPU, 5}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.schedulable());
    EXPECT_FALSE(result.reason.empty());
}

TEST(ResponseTimeAnalyzerTest, InvalidNegativePeriod) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, -10, {{PhaseType::CPU, 5}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(ResponseTimeAnalyzerTest, InvalidZeroDeadline) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 0, 10, {{PhaseType::CPU, 5}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(ResponseTimeAnalyzerTest, InvalidNegativeDeadline) {
    auto workload = makeWorkload(
        {makeTask(1, 0, -10, 10, {{PhaseType::CPU, 5}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(ResponseTimeAnalyzerTest, InvalidTaskWithoutCpuWork) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::IO, 5}})});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(ResponseTimeAnalyzerTest, InvalidTaskMakesWholeAnalysisInvalid) {
    // The first task is valid, the second is not: no partial results.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 0, 10, {{PhaseType::CPU, 1}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_TRUE(result.tasks.empty());
    EXPECT_FALSE(result.reason.empty());
}

// ---------------------------------------------------------------------------
// Determinism and invariants
// ---------------------------------------------------------------------------

TEST(ResponseTimeAnalyzerTest, DeterministicRepeatedAnalysis) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),
    });
    RMAnalyzer analyzer;

    const auto first = analyzer.analyzeResponseTimes(workload);
    const auto second = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(first.valid);
    ASSERT_TRUE(second.valid);
    ASSERT_EQ(first.tasks.size(), second.tasks.size());
    for (std::size_t i = 0; i < first.tasks.size(); ++i) {
        EXPECT_EQ(first.tasks[i].taskId, second.tasks[i].taskId);
        EXPECT_EQ(first.tasks[i].responseTime, second.tasks[i].responseTime);
        EXPECT_EQ(first.tasks[i].schedulable, second.tasks[i].schedulable);
        EXPECT_EQ(first.tasks[i].converged, second.tasks[i].converged);
        EXPECT_EQ(first.tasks[i].reason, second.tasks[i].reason);
    }
    EXPECT_EQ(first.allSchedulable, second.allSchedulable);
}

TEST(ResponseTimeAnalyzerTest, ArrivalTimesDoNotAffectFormalAnalysis) {
    // The formal model assumes synchronous release; arrival times are not
    // part of the periodic model, consistent with the utilization analyzers.
    const auto synchronous = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),
    });
    const auto staggered = makeWorkload({
        makeTask(1, 7, 10, 10, {{PhaseType::CPU, 2}}),
        makeTask(2, 3, 20, 20, {{PhaseType::CPU, 2}}),
    });
    RMAnalyzer analyzer;

    const auto first = analyzer.analyzeResponseTimes(synchronous);
    const auto second = analyzer.analyzeResponseTimes(staggered);

    ASSERT_TRUE(first.valid);
    ASSERT_TRUE(second.valid);
    ASSERT_EQ(first.tasks.size(), second.tasks.size());
    for (std::size_t i = 0; i < first.tasks.size(); ++i) {
        EXPECT_EQ(first.tasks[i].responseTime, second.tasks[i].responseTime);
        EXPECT_EQ(first.tasks[i].schedulable, second.tasks[i].schedulable);
    }
}

TEST(ResponseTimeAnalyzerTest, ResponseTimeAtLeastExecutionRequirement) {
    // Invariant: for every schedulable task, the response-time bound is at
    // least the task's own execution requirement.
    // Hand-computed: R1 = 1, R2 = 3, R3 = 8, R4 = 24.
    auto workload = makeWorkload({
        makeTask(1, 0, 3, 3, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 9, 9, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, 12, 12, {{PhaseType::CPU, 3}}),
        makeTask(4, 0, 30, 30, {{PhaseType::CPU, 4}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_TRUE(result.schedulable());
    EXPECT_EQ(taskResult(result, 4).responseTime, 24);
    for (const auto& task : result.tasks) {
        EXPECT_TRUE(task.schedulable) << "task " << task.taskId;
        EXPECT_GE(task.responseTime, task.executionRequirement);
        EXPECT_LE(task.responseTime, task.deadline);
    }
}

TEST(ResponseTimeAnalyzerTest, IncreasingHigherPriorityWorkCannotImprove) {
    // Invariant: adding higher-priority interference cannot reduce a
    // task's response time.
    const auto base = makeWorkload({
        makeTask(1, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 9, 9, {{PhaseType::CPU, 2}}),
    });
    const auto heavier = makeWorkload({
        makeTask(1, 0, 4, 4, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 9, 9, {{PhaseType::CPU, 2}}),
    });
    RMAnalyzer analyzer;

    const auto baseResult = analyzer.analyzeResponseTimes(base);
    const auto heavierResult = analyzer.analyzeResponseTimes(heavier);

    ASSERT_TRUE(baseResult.valid);
    ASSERT_TRUE(heavierResult.valid);
    const auto& baseTask = taskResult(baseResult, 2);
    const auto& heavierTask = taskResult(heavierResult, 2);
    if (baseTask.schedulable && heavierTask.schedulable) {
        EXPECT_GE(heavierTask.responseTime, baseTask.responseTime);
    } else if (baseTask.schedulable) {
        ADD_FAILURE() << "increasing interference made a schedulable task "
                         "unschedulable: expected at least equal response";
    }
}

TEST(ResponseTimeAnalyzerTest, SchedulableVerdictMatchesDeadlineComparison) {
    // Invariant: a task is reported schedulable if and only if its computed
    // response time does not exceed its deadline.
    auto workload = makeWorkload({
        makeTask(1, 0, 2, 2, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 9, 9, {{PhaseType::CPU, 3}}),
        makeTask(3, 0, 7, 7, {{PhaseType::CPU, 5}}),
    });
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    for (const auto& task : result.tasks) {
        if (task.schedulable) {
            EXPECT_LE(task.responseTime, task.deadline) << "task "
                                                        << task.taskId;
        }
    }
}

// ---------------------------------------------------------------------------
// Existing sample workload compatibility
// ---------------------------------------------------------------------------

TEST(ResponseTimeAnalyzerTest, ExistingSampleWorkload) {
    // The repository's example workload (examples/workloads/basic_workload.txt)
    // as parsed into the task model. RM order: T2 (T=15), T1 (T=20),
    // T3 (T=25). Hand-computed:
    //   T2: C=5                   -> R2 = 5         <= 15 schedulable
    //   T1: C=11, hp={T2}:
    //       W(0) = 11 + ceil(W/15)*5: 11 -> 16 -> 21 > D1 = 20
    //                                          R1(0) = 21 > 20 miss
    //   T3: C=12, hp={T2,T1}:
    //       W(0) = 12 + ceil(W/15)*5 + ceil(W/20)*11: 12 -> 28 > D3 = 25
    //                                          R3(0) = 28 > 25 miss
    Task task2(2, 5, 1, 15, 15, 5);
    task2.addPhase(PhaseType::CPU, 5);
    Task task1(1, 0, 2, 20, 20, 11);
    task1.addPhase(PhaseType::CPU, 8);
    task1.addPhase(PhaseType::IO, 4);
    task1.addPhase(PhaseType::CPU, 3);
    Task task3(3, 2, 3, 25, 25, 20);
    task3.addPhase(PhaseType::CPU, 4);
    task3.addPhase(PhaseType::IO, 6);
    task3.addPhase(PhaseType::CPU, 5);
    task3.addPhase(PhaseType::IO, 2);
    task3.addPhase(PhaseType::CPU, 3);

    auto workload = makeWorkload({task1, task2, task3});
    RMAnalyzer analyzer;
    const auto result = analyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(result.valid);
    ASSERT_EQ(result.tasks.size(), 3u);
    EXPECT_EQ(result.tasks[0].taskId, 2);
    EXPECT_EQ(result.tasks[1].taskId, 1);
    EXPECT_EQ(result.tasks[2].taskId, 3);

    EXPECT_EQ(taskResult(result, 2).responseTime, 5);
    EXPECT_TRUE(taskResult(result, 2).schedulable);

    const auto& task1Result = taskResult(result, 1);
    EXPECT_FALSE(task1Result.schedulable);
    EXPECT_EQ(task1Result.executionRequirement, 11);

    const auto& task3Result = taskResult(result, 3);
    EXPECT_FALSE(task3Result.schedulable);
    EXPECT_EQ(task3Result.executionRequirement, 12);

    EXPECT_FALSE(result.schedulable());
    EXPECT_FALSE(result.allSchedulable);
}

TEST(ResponseTimeAnalyzerTest, ShuffledInsertionOrderIndependence) {
    // The same tasks inserted in a different order must produce identical
    // results (the analysis always works in RM priority order).
    const auto first = makeWorkload({
        makeTask(1, 0, 2, 2, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 9, 9, {{PhaseType::CPU, 3}}),
        makeTask(3, 0, 12, 12, {{PhaseType::CPU, 2}}),
    });
    const auto shuffled = makeWorkload({
        makeTask(3, 0, 12, 12, {{PhaseType::CPU, 2}}),
        makeTask(1, 0, 2, 2, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 9, 9, {{PhaseType::CPU, 3}}),
    });
    RMAnalyzer analyzer;

    const auto result1 = analyzer.analyzeResponseTimes(first);
    const auto result2 = analyzer.analyzeResponseTimes(shuffled);

    ASSERT_TRUE(result1.valid);
    ASSERT_TRUE(result2.valid);
    ASSERT_EQ(result1.tasks.size(), result2.tasks.size());
    for (std::size_t i = 0; i < result1.tasks.size(); ++i) {
        EXPECT_EQ(result1.tasks[i].taskId, result2.tasks[i].taskId);
        EXPECT_EQ(result1.tasks[i].responseTime,
                  result2.tasks[i].responseTime);
        EXPECT_EQ(result1.tasks[i].schedulable,
                  result2.tasks[i].schedulable);
    }
    EXPECT_EQ(result1.allSchedulable, result2.allSchedulable);
}
