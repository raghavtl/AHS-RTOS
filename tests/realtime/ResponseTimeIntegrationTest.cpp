#include <gtest/gtest.h>
#include <memory>

#include "src/core/Task.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/realtime/DeadlineAnalyzer.h"
#include "src/realtime/EDFAnalyzer.h"
#include "src/realtime/RMAnalyzer.h"
#include "src/realtime/SchedulabilityAnalyzer.h"
#include "src/realtime/UtilizationAnalyzer.h"
#include "src/scheduler/RMScheduler.h"
#include "src/scheduler/Scheduler.h"
#include "src/workload/Workload.h"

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

ExecutionResult runWithRm(const Workload& workload) {
    ExecutionEngine engine(workload, std::make_unique<RMScheduler>());
    return engine.run();
}

const ResponseTimeTaskResult& taskResultFor(const ResponseTimeResult& result,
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
// Full pipeline: workload -> task model -> RM priority -> response-time
// analysis -> existing real-time analysis -> real RM execution -> deadlines
// ---------------------------------------------------------------------------

TEST(ResponseTimeIntegrationTest, SchedulableWorkloadAgreesAcrossLayers) {
    // T1: C=1, T=2; T2: C=1, T=5. U = 0.7.
    auto workload = makeWorkload({
        makeTask(1, 0, 2, 2, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 5, 5, {{PhaseType::CPU, 1}}),
    });

    RMAnalyzer rmAnalyzer;
    const auto responseTimes = rmAnalyzer.analyzeResponseTimes(workload);
    ASSERT_TRUE(responseTimes.valid);
    EXPECT_TRUE(responseTimes.schedulable());

    // Existing analyzers agree: the utilization bound test also proves it.
    SchedulabilityAnalyzer schedulability;
    EXPECT_EQ(
        schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC).status,
        SchedulabilityStatus::SCHEDULABLE);
    EXPECT_EQ(
        schedulability.analyze(workload, RealtimePolicy::EDF).status,
        SchedulabilityStatus::SCHEDULABLE);

    // The real RM execution completes every task within its deadline.
    const auto result = runWithRm(workload);
    ASSERT_TRUE(result.allCompleted());
    const DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0u);
}

TEST(ResponseTimeIntegrationTest, ExactTestProvesWhereBoundIsNotProven) {
    // U = 0.5 + 1/3 = 0.8333 > bound(2) = 0.8284: the classical RM bound is
    // inconclusive, but the exact response-time analysis proves the workload
    // schedulable, and the real RM execution confirms it.
    auto workload = makeWorkload({
        makeTask(1, 0, 2, 2, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 9, 9, {{PhaseType::CPU, 3}}),
    });

    RMAnalyzer rmAnalyzer;
    const auto responseTimes = rmAnalyzer.analyzeResponseTimes(workload);
    ASSERT_TRUE(responseTimes.valid);
    EXPECT_TRUE(responseTimes.schedulable());

    const auto boundResult =
        rmAnalyzer.analyze(workload);
    ASSERT_TRUE(boundResult.valid);
    EXPECT_EQ(boundResult.status, SchedulabilityStatus::NOT_PROVEN);

    // EDF analysis: U <= 1 with implicit deadlines -> exact schedulable.
    SchedulabilityAnalyzer schedulability;
    EXPECT_EQ(
        schedulability.analyze(workload, RealtimePolicy::EDF).status,
        SchedulabilityStatus::SCHEDULABLE);

    // Real RM execution: T1 runs [0,1), T2 runs [1,4) -> completes at 4.
    const auto result = runWithRm(workload);
    ASSERT_TRUE(result.allCompleted());
    const auto completion = result.completionTime(2);
    ASSERT_TRUE(completion.has_value());
    EXPECT_LE(*completion, 9);
    // The simulated completion time is below the formal bound: the bound is
    // a worst-case guarantee, not a prediction of this one-shot simulation.
    EXPECT_LE(*completion, taskResultFor(responseTimes, 2).responseTime);

    const DeadlineAnalyzer deadlineAnalyzer;
    EXPECT_TRUE(
        deadlineAnalyzer.analyze(workload, result).allDeadlinesMet);
}

TEST(ResponseTimeIntegrationTest, UnschedulableWorkloadAgreesAcrossLayers) {
    // T1: C=1, T=2; T2: C=4, T=5. U = 1.3 -> infeasible.
    auto workload = makeWorkload({
        makeTask(1, 0, 2, 2, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 5, 5, {{PhaseType::CPU, 4}}),
    });

    RMAnalyzer rmAnalyzer;
    const auto responseTimes = rmAnalyzer.analyzeResponseTimes(workload);
    ASSERT_TRUE(responseTimes.valid);
    EXPECT_FALSE(responseTimes.schedulable());

    SchedulabilityAnalyzer schedulability;
    EXPECT_EQ(
        schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC).status,
        SchedulabilityStatus::NOT_SCHEDULABLE);
    EXPECT_EQ(
        schedulability.analyze(workload, RealtimePolicy::EDF).status,
        SchedulabilityStatus::NOT_SCHEDULABLE);

    UtilizationAnalyzer utilization;
    const auto utilizationResult = utilization.analyze(workload);
    ASSERT_TRUE(utilizationResult.valid);
    EXPECT_TRUE(utilizationResult.exceedsCapacity);
}

TEST(ResponseTimeIntegrationTest, InvalidWorkloadRejectedByEveryLayer) {
    // Zero period: every analyzer must reject the workload.
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 0, {{PhaseType::CPU, 5}})});

    RMAnalyzer rmAnalyzer;
    const auto responseTimes = rmAnalyzer.analyzeResponseTimes(workload);
    EXPECT_FALSE(responseTimes.valid);
    EXPECT_FALSE(responseTimes.reason.empty());

    EXPECT_EQ(rmAnalyzer.analyze(workload).status,
              SchedulabilityStatus::INVALID_INPUT);

    SchedulabilityAnalyzer schedulability;
    EXPECT_EQ(
        schedulability.analyze(workload, RealtimePolicy::EDF).status,
        SchedulabilityStatus::INVALID_INPUT);
    EXPECT_EQ(
        schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC).status,
        SchedulabilityStatus::INVALID_INPUT);

    UtilizationAnalyzer utilization;
    EXPECT_FALSE(utilization.analyze(workload).valid);
}

TEST(ResponseTimeIntegrationTest, EmptyWorkloadAgreesAcrossLayers) {
    const Workload workload;

    RMAnalyzer rmAnalyzer;
    const auto responseTimes = rmAnalyzer.analyzeResponseTimes(workload);
    ASSERT_TRUE(responseTimes.valid);
    EXPECT_TRUE(responseTimes.schedulable());

    EXPECT_EQ(rmAnalyzer.analyze(workload).status,
              SchedulabilityStatus::SCHEDULABLE);

    SchedulabilityAnalyzer schedulability;
    EXPECT_EQ(
        schedulability.analyze(workload, RealtimePolicy::EDF).status,
        SchedulabilityStatus::SCHEDULABLE);
}

TEST(ResponseTimeIntegrationTest, ConstrainedDeadlineWorkloadSchedulable) {
    // D < T with interference: T1: C=1, T=5, D=5; T2: C=3, T=10, D=8.
    // R2 = 3 + ceil(R2/5)*1 = 4 <= 8.
    auto workload = makeWorkload({
        makeTask(1, 0, 5, 5, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 8, 10, {{PhaseType::CPU, 3}}),
    });

    RMAnalyzer rmAnalyzer;
    const auto responseTimes = rmAnalyzer.analyzeResponseTimes(workload);
    ASSERT_TRUE(responseTimes.valid);
    EXPECT_TRUE(responseTimes.schedulable());

    const auto result = runWithRm(workload);
    ASSERT_TRUE(result.allCompleted());
    const auto completion = result.completionTime(2);
    ASSERT_TRUE(completion.has_value());
    EXPECT_LE(*completion, 8);
}

TEST(ResponseTimeIntegrationTest, DeterministicPipelineRepeatedExecution) {
    auto workload = makeWorkload({
        makeTask(1, 0, 3, 3, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 9, 9, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, 12, 12, {{PhaseType::CPU, 2}}),
    });

    RMAnalyzer rmAnalyzer;
    const auto first = rmAnalyzer.analyzeResponseTimes(workload);
    const auto second = rmAnalyzer.analyzeResponseTimes(workload);

    ASSERT_TRUE(first.valid);
    ASSERT_TRUE(second.valid);
    EXPECT_EQ(first.schedulable(), second.schedulable());
    ASSERT_EQ(first.tasks.size(), second.tasks.size());
    for (std::size_t i = 0; i < first.tasks.size(); ++i) {
        EXPECT_EQ(first.tasks[i].responseTime, second.tasks[i].responseTime);
        EXPECT_EQ(first.tasks[i].schedulable, second.tasks[i].schedulable);
        EXPECT_EQ(first.tasks[i].reason, second.tasks[i].reason);
    }

    // The real execution is also deterministic across repeated runs.
    const auto result1 = runWithRm(workload);
    const auto result2 = runWithRm(workload);
    EXPECT_EQ(result1.totalTime(), result2.totalTime());
    EXPECT_EQ(result1.cpuBusyTime(), result2.cpuBusyTime());
}

TEST(ResponseTimeIntegrationTest, LargeWorkloadThroughRealPipeline) {
    // 30 tasks with T = D = 1000 and C = 1: formal analysis proves every
    // task schedulable and the real RM execution meets all deadlines.
    Workload workload;
    for (int i = 1; i <= 30; ++i) {
        workload.addTask(
            makeTask(i, 0, 1000, 1000, {{PhaseType::CPU, 1}}));
    }

    RMAnalyzer rmAnalyzer;
    const auto responseTimes = rmAnalyzer.analyzeResponseTimes(workload);
    ASSERT_TRUE(responseTimes.valid);
    ASSERT_EQ(responseTimes.tasks.size(), 30u);
    EXPECT_TRUE(responseTimes.schedulable());

    const auto result = runWithRm(workload);
    ASSERT_TRUE(result.allCompleted());
    const DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
}

TEST(ResponseTimeIntegrationTest, MixedCpuIoWorkloadUsesCpuOnlySemantics) {
    // Mixed CPU/I/O task: the formal analysis counts only CPU phases
    // (cpuExecutionRequirement), exactly like every other real-time analyzer.
    // The simulation additionally models I/O phases as non-CPU time, so the
    // simulated completion time may exceed the formal CPU-only bound: the
    // bound is a guarantee for the documented CPU-only formal model, not a
    // prediction of the I/O-aware simulation. This distinction is explicit.
    auto workload = makeWorkload({
        makeTask(1, 0, 6, 6,
                 {{PhaseType::CPU, 2}, {PhaseType::IO, 4}, {PhaseType::CPU, 1}}),
        makeTask(2, 0, 12, 12,
                 {{PhaseType::CPU, 2}, {PhaseType::IO, 2}, {PhaseType::CPU, 1}}),
    });

    RMAnalyzer rmAnalyzer;
    const auto responseTimes = rmAnalyzer.analyzeResponseTimes(workload);
    ASSERT_TRUE(responseTimes.valid);
    EXPECT_TRUE(responseTimes.schedulable());
    // CPU-only requirement: 2 + 1 = 3 for both tasks; R1 = 3, R2 = 6.
    EXPECT_EQ(taskResultFor(responseTimes, 1).executionRequirement, 3);
    EXPECT_EQ(taskResultFor(responseTimes, 1).responseTime, 3);
    EXPECT_EQ(taskResultFor(responseTimes, 2).responseTime, 6);

    // The simulation must still execute the real workload to completion.
    const auto result = runWithRm(workload);
    EXPECT_TRUE(result.allCompleted());
    // Formal response-time bounds are below the simulated wall-clock
    // completion because the CPU-only model excludes I/O blocking time.
    const auto completion1 = result.completionTime(1);
    const auto completion2 = result.completionTime(2);
    ASSERT_TRUE(completion1.has_value());
    ASSERT_TRUE(completion2.has_value());
    EXPECT_GE(*completion1, taskResultFor(responseTimes, 1).responseTime);
    EXPECT_GE(*completion2, taskResultFor(responseTimes, 2).responseTime);
}
