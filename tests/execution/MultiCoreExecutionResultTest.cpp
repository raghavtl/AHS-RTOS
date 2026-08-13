#include <gtest/gtest.h>

#include <memory>
#include <utility>
#include <vector>

#include "src/core/Task.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/scheduler/Scheduler.h"
#include "src/workload/Workload.h"

using namespace ahs;

namespace {

Workload makeWorkload(std::initializer_list<Task> tasks) {
    Workload workload;
    for (const auto& task : tasks) {
        workload.addTask(task);
    }
    return workload;
}

Task makeTask(int id, int arrival,
              std::initializer_list<std::pair<PhaseType, int>> phases) {
    Task task(id, arrival);
    for (const auto& [type, duration] : phases) {
        task.addPhase(type, duration);
    }
    return task;
}

} // namespace

TEST(MultiCoreExecutionResultTest, PerCoreMetricsBusyIdleAndUtilization) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}}),
    });
    ExecutionEngine engine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    EXPECT_EQ(result.coreCount(), 2u);
    EXPECT_EQ(result.totalTime(), 4);
    EXPECT_EQ(result.cpuBusyTime(), 6);

    const auto metrics = result.perCoreMetrics();
    ASSERT_EQ(metrics.size(), 2u);
    EXPECT_EQ(metrics[0].coreId, 0);
    EXPECT_EQ(metrics[0].busyTime, 4);
    EXPECT_EQ(metrics[0].idleTime, 0);
    EXPECT_DOUBLE_EQ(metrics[0].utilization, 1.0);
    EXPECT_EQ(metrics[1].coreId, 1);
    EXPECT_EQ(metrics[1].busyTime, 2);
    // Core 1 completes its task at t=2 and idles until the run ends at t=4.
    EXPECT_EQ(metrics[1].idleTime, 2);
    EXPECT_DOUBLE_EQ(metrics[1].utilization, 0.5);
}

TEST(MultiCoreExecutionResultTest, IdleTimeRecordedOnIdleCores) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 3}}),
    });
    ExecutionEngine engine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 3);
    EXPECT_EQ(result.cpuBusyTime(), 3);
    EXPECT_EQ(result.cpuIdleTime(), 3);

    const auto metrics = result.perCoreMetrics();
    ASSERT_EQ(metrics.size(), 2u);
    EXPECT_EQ(metrics[0].busyTime, 3);
    EXPECT_EQ(metrics[0].idleTime, 0);
    EXPECT_EQ(metrics[1].busyTime, 0);
    EXPECT_EQ(metrics[1].idleTime, 3);
}

TEST(MultiCoreExecutionResultTest, OverallCapacityUtilization) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 4}, {PhaseType::IO, 2}, {PhaseType::CPU, 2}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 2}, {PhaseType::CPU, 1}}),
    });
    ExecutionEngine engine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    // totalBusy / (totalTime * cores).
    const double expected =
        static_cast<double>(result.cpuBusyTime()) /
        (static_cast<double>(result.totalTime()) *
         static_cast<double>(result.coreCount()));
    EXPECT_DOUBLE_EQ(result.overallCapacityUtilization(), expected);
    EXPECT_LE(result.overallCapacityUtilization(), 1.0);
}

TEST(MultiCoreExecutionResultTest, OverallUtilizationNeverExceedsOne) {
    // Overload a 2-core system: more CPU work than the cores can hold.
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 8}}),
        makeTask(2, 0, {{PhaseType::CPU, 8}}),
        makeTask(3, 0, {{PhaseType::CPU, 8}}),
    });
    ExecutionEngine engine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    EXPECT_LE(result.overallCapacityUtilization(), 1.0);
    // T1 and T2 run [0, 8); T3 (non-preemptive) runs alone on one core
    // [8, 16) while the other core idles.
    EXPECT_EQ(result.totalTime(), 16);
    EXPECT_EQ(result.cpuBusyTime(), 24);
    EXPECT_DOUBLE_EQ(result.overallCapacityUtilization(), 24.0 / 32.0);
}

TEST(MultiCoreExecutionResultTest, EmptyWorkloadMetricsZero) {
    Workload workload;
    ExecutionEngine engine(workload, std::make_unique<LowestTaskIdScheduler>(), 3);
    const auto result = engine.run();

    EXPECT_EQ(result.coreCount(), 3u);
    EXPECT_EQ(result.totalTime(), 0);
    EXPECT_EQ(result.cpuBusyTime(), 0);
    EXPECT_EQ(result.cpuIdleTime(), 0);
    // One zeroed metrics entry is still reported per configured core.
    ASSERT_EQ(result.perCoreMetrics().size(), 3u);
    for (const auto& m : result.perCoreMetrics()) {
        EXPECT_EQ(m.busyTime, 0);
        EXPECT_EQ(m.idleTime, 0);
        EXPECT_DOUBLE_EQ(m.utilization, 0.0);
    }
    EXPECT_DOUBLE_EQ(result.overallCapacityUtilization(), 0.0);
}

TEST(MultiCoreExecutionResultTest, AllCompletedWithCoreCount) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 2}}),
        makeTask(2, 1, {{PhaseType::CPU, 2}}),
    });
    ExecutionEngine engine(workload, std::make_unique<LowestTaskIdScheduler>(), 3);
    const auto result = engine.run();

    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.completionTime(1), 2);
    EXPECT_EQ(result.completionTime(2), 3);
    EXPECT_EQ(result.coreCount(), 3u);
}

TEST(MultiCoreExecutionResultTest, SingleCoreMetricsMatchPreviousTotals) {
    auto workload = makeWorkload({
        makeTask(1, 0,
                {{PhaseType::CPU, 2}, {PhaseType::IO, 3}, {PhaseType::CPU, 1}}),
        makeTask(2, 2, {{PhaseType::CPU, 2}}),
    });
    ExecutionEngine engine(workload, std::make_unique<LowestTaskIdScheduler>(), 1);
    const auto result = engine.run();

    EXPECT_EQ(result.coreCount(), 1u);
    EXPECT_EQ(result.cpuBusyTime(), result.perCoreMetrics()[0].busyTime);
    EXPECT_EQ(result.cpuIdleTime(), result.perCoreMetrics()[0].idleTime);
    // busy + idle == total time on the only core.
    EXPECT_EQ(result.perCoreMetrics()[0].busyTime +
                  result.perCoreMetrics()[0].idleTime,
              result.totalTime());
}

TEST(MultiCoreExecutionResultTest, SumOfCoreMetricsEqualsTotals) {
    auto workload = makeWorkload({
        makeTask(1, 0,
                {{PhaseType::CPU, 3}, {PhaseType::IO, 2}, {PhaseType::CPU, 3}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}}),
        makeTask(3, 1, {{PhaseType::CPU, 2}, {PhaseType::IO, 1}}),
    });
    ExecutionEngine engine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    int busySum = 0;
    int idleSum = 0;
    for (const auto& m : result.perCoreMetrics()) {
        busySum += m.busyTime;
        idleSum += m.idleTime;
    }
    EXPECT_EQ(busySum, result.cpuBusyTime());
    EXPECT_EQ(idleSum, result.cpuIdleTime());
}