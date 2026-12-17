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
#include "src/scheduler/EDFScheduler.h"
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

ExecutionResult runWith(const Workload& workload,
                        std::unique_ptr<Scheduler> scheduler) {
    ExecutionEngine engine(workload, std::move(scheduler));
    return engine.run();
}

} // namespace

TEST(RealtimeIntegrationTest, EdfSchedulableWorkloadMeetsAllDeadlines) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(3, 0, 10, 10, {{PhaseType::CPU, 3}}),
    });

    // U = 0.9 <= 1 and implicit deadlines: EDF analysis proves schedulability.
    SchedulabilityAnalyzer schedulability;
    const auto edf = schedulability.analyze(workload, RealtimePolicy::EDF);
    EXPECT_EQ(edf.status, SchedulabilityStatus::SCHEDULABLE);

    // The real EDF execution completes every task within its deadline.
    const auto result = runWith(workload, std::make_unique<EDFScheduler>());

    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 9);
    EXPECT_EQ(result.cpuBusyTime(), 9);

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0u);
}

TEST(RealtimeIntegrationTest, OverCapacityWorkloadFailsEdfAndMissesDeadline) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 6}}),
    });

    SchedulabilityAnalyzer schedulability;
    const auto edf = schedulability.analyze(workload, RealtimePolicy::EDF);
    const auto rm = schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC);
    EXPECT_EQ(edf.status, SchedulabilityStatus::NOT_SCHEDULABLE);
    EXPECT_EQ(rm.status, SchedulabilityStatus::NOT_SCHEDULABLE);

    // Under the real RM execution, the lower-priority task (longer period is
    // lower priority; here both have equal periods so task 2 runs second)
    // completes after its deadline.
    const auto result = runWith(workload, std::make_unique<RMScheduler>());

    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 12);

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_FALSE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 1u);
    EXPECT_TRUE(deadlines.taskResults[0].metDeadline);
    EXPECT_FALSE(deadlines.taskResults[1].metDeadline);
}

TEST(RealtimeIntegrationTest, UtilizationMatchesExecutionBusyTime) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),
    });
    const auto result = runWith(workload, std::make_unique<LowestTaskIdScheduler>());

    // CPU busy time equals total CPU execution requirement; per-task
    // utilization is CPU requirement / period.
    EXPECT_EQ(result.cpuBusyTime(), 6);
    EXPECT_EQ(result.totalTime(), 6);

    UtilizationAnalyzer analyzer;
    const auto utilization = analyzer.analyze(workload);
    ASSERT_TRUE(utilization.valid);
    EXPECT_DOUBLE_EQ(utilization.totalUtilization, 0.5);
    EXPECT_DOUBLE_EQ(utilization.perTask[0].utilization, 0.4);
    EXPECT_DOUBLE_EQ(utilization.perTask[1].utilization, 0.1);
}

TEST(RealtimeIntegrationTest, WorkloadIndependenceOneTask) {
    auto workload = makeWorkload(
        {makeTask(7, 3, 50, 50, {{PhaseType::CPU, 10}})});

    UtilizationAnalyzer utilizationAnalyzer;
    const auto utilization = utilizationAnalyzer.analyze(workload);
    ASSERT_TRUE(utilization.valid);
    EXPECT_DOUBLE_EQ(utilization.totalUtilization, 0.2);

    SchedulabilityAnalyzer schedulability;
    EXPECT_EQ(schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC).status,
              SchedulabilityStatus::SCHEDULABLE);
    EXPECT_EQ(schedulability.analyze(workload, RealtimePolicy::EDF).status,
              SchedulabilityStatus::SCHEDULABLE);

    const auto result = runWith(workload, std::make_unique<EDFScheduler>());
    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0u);
}

TEST(RealtimeIntegrationTest, WorkloadIndependenceNonSequentialIds) {
    auto workload = makeWorkload({
        makeTask(5, 0, 20, 20, {{PhaseType::CPU, 4}}),
        makeTask(20, 2, 30, 30, {{PhaseType::CPU, 2}}),
        makeTask(3, 1, 15, 15, {{PhaseType::CPU, 3}}),
        makeTask(15, 0, 25, 25, {{PhaseType::CPU, 5}}),
    });

    UtilizationAnalyzer utilizationAnalyzer;
    const auto utilization = utilizationAnalyzer.analyze(workload);
    ASSERT_TRUE(utilization.valid);
    // Sum in the same task order as the analyzer accumulates it.
    EXPECT_DOUBLE_EQ(utilization.totalUtilization,
                     0.2 + 2.0 / 30.0 + 3.0 / 15.0 + 0.2);
    ASSERT_EQ(utilization.perTask.size(), 4u);
    EXPECT_EQ(utilization.perTask[0].taskId, 5);
    EXPECT_EQ(utilization.perTask[1].taskId, 20);
    EXPECT_EQ(utilization.perTask[2].taskId, 3);
    EXPECT_EQ(utilization.perTask[3].taskId, 15);

    // Every task has an implicit deadline (deadline == period).
    SchedulabilityAnalyzer schedulability;
    const auto edf = schedulability.analyze(workload, RealtimePolicy::EDF);
    EXPECT_EQ(edf.status, SchedulabilityStatus::SCHEDULABLE);

    const auto result = runWith(workload, std::make_unique<EDFScheduler>());
    EXPECT_TRUE(result.allCompleted());

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
}

TEST(RealtimeIntegrationTest, WorkloadIndependenceManyTasks) {
    Workload workload;
    for (int i = 1; i <= 20; ++i) {
        workload.addTask(
            makeTask(i, 0, 100, 100, {{PhaseType::CPU, 2}}));
    }

    UtilizationAnalyzer utilizationAnalyzer;
    const auto utilization = utilizationAnalyzer.analyze(workload);
    ASSERT_TRUE(utilization.valid);
    EXPECT_DOUBLE_EQ(utilization.totalUtilization, 0.4);

    SchedulabilityAnalyzer schedulability;
    const auto edf = schedulability.analyze(workload, RealtimePolicy::EDF);
    EXPECT_EQ(edf.status, SchedulabilityStatus::SCHEDULABLE);

    const auto result = runWith(workload, std::make_unique<EDFScheduler>());
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 40);

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
    ASSERT_EQ(deadlines.taskResults.size(), 20u);
    for (std::size_t i = 0; i < deadlines.taskResults.size(); ++i) {
        EXPECT_EQ(deadlines.taskResults[i].taskId,
                  static_cast<int>(i) + 1);
        EXPECT_TRUE(deadlines.taskResults[i].metDeadline);
    }
}

TEST(RealtimeIntegrationTest, DeterministicRepeatedExecutionAndAnalysis) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}}),
        makeTask(2, 2, 15, 15, {{PhaseType::CPU, 2}}),
        makeTask(3, 5, 20, 20, {{PhaseType::CPU, 3}}),
    });

    SchedulabilityAnalyzer schedulability;
    UtilizationAnalyzer utilizationAnalyzer;
    DeadlineAnalyzer deadlineAnalyzer;

    const auto run1 = runWith(workload, std::make_unique<EDFScheduler>());
    const auto run2 = runWith(workload, std::make_unique<EDFScheduler>());
    EXPECT_EQ(run1.totalTime(), run2.totalTime());
    EXPECT_EQ(run1.trace().size(), run2.trace().size());

    const auto analysis1 = schedulability.analyze(workload, RealtimePolicy::EDF);
    const auto analysis2 = schedulability.analyze(workload, RealtimePolicy::EDF);
    EXPECT_EQ(analysis1.status, analysis2.status);

    const auto util1 = utilizationAnalyzer.analyze(workload);
    const auto util2 = utilizationAnalyzer.analyze(workload);
    EXPECT_DOUBLE_EQ(util1.totalUtilization, util2.totalUtilization);

    const auto deadlines1 = deadlineAnalyzer.analyze(workload, run1);
    const auto deadlines2 = deadlineAnalyzer.analyze(workload, run2);
    EXPECT_EQ(deadlines1.allDeadlinesMet, deadlines2.allDeadlinesMet);
    EXPECT_EQ(deadlines1.missedCount, deadlines2.missedCount);
}

TEST(RealtimeIntegrationTest, RmAnalyzerSchedulableWorkloadMeetsDeadlines) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, 30, 30, {{PhaseType::CPU, 2}}),
    });

    RMAnalyzer rmAnalyzer;
    const auto rm = rmAnalyzer.analyze(workload);
    EXPECT_EQ(rm.status, SchedulabilityStatus::SCHEDULABLE);

    const auto result = runWith(workload, std::make_unique<RMScheduler>());
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 6);

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
}
