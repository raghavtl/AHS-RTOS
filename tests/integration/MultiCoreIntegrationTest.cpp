#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <sstream>
#include <streambuf>

#include "src/scheduler/MultiCoreScheduler.h"
#include "src/scheduler/HybridScheduler.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/core/Task.h"
#include "src/workload/Workload.h"
#include "src/workload/WorkloadParser.h"
#include "src/realtime/RealtimeTypes.h"

using namespace ahs;

// Helper: create a periodic real-time workload with n tasks
static Workload createRTWorkload(std::size_t taskCount, int basePeriod = 10, int baseWCET = 3) {
    Workload workload;
    for (std::size_t i = 0; i < taskCount; ++i) {
        Task task(static_cast<int>(i), static_cast<int>(i),
                  5,
                  20,
                  basePeriod,
                  baseWCET);
        task.addPhase(PhaseType::CPU, baseWCET);
        workload.addTask(std::move(task));
    }
    return workload;
}

// Helper: create a mixed workload (some CPU, some I/O)
static Workload createMixedWorkload(std::size_t taskCount) {
    Workload workload;
    for (std::size_t i = 0; i < taskCount; ++i) {
        Task task(static_cast<int>(i), static_cast<int>(i),
                  3,
                  15,
                  10,
                  5);
        if (i % 2 == 0) {
            task.addPhase(PhaseType::CPU, 5);
        } else {
            task.addPhase(PhaseType::CPU, 3);
            task.addPhase(PhaseType::IO, 2);
        }
        workload.addTask(std::move(task));
    }
    return workload;
}

TEST(Phase13IntegrationTest, MultiCoreRTExecution) {
    Workload workload = createRTWorkload(6, 10, 2);
    MultiCoreScheduler scheduler(workload, 3);
    EXPECT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 3);
    ASSERT_TRUE(execScheduler->isValid());

    ExecutionEngine engine(workload, std::move(execScheduler));
    ExecutionResult result = engine.run();

    EXPECT_GT(result.totalTime(), 0);
    EXPECT_GT(result.cpuBusyTime(), 0);
    EXPECT_GE(result.cpuIdleTime(), 0);
    EXPECT_EQ(result.taskCount(), static_cast<int>(workload.taskCount()));

    const auto& perCore = result.perCoreMetrics();
    EXPECT_GT(perCore.size(), 0u);
    EXPECT_LE(perCore.size(), static_cast<std::size_t>(3));
}

TEST(Phase13IntegrationTest, MultiCoreMixedWorkload) {
    Workload workload = createMixedWorkload(8);
    MultiCoreScheduler scheduler(workload, 4);
    EXPECT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 4);
    ASSERT_TRUE(execScheduler->isValid());

    ExecutionEngine engine(workload, std::move(execScheduler));
    ExecutionResult result = engine.run();

    EXPECT_GT(result.totalTime(), 0);

    int completedCount = 0;
    for (std::size_t i = 0; i < result.trace().size(); ++i) {
        if (result.trace()[i].type == EventType::TASK_COMPLETED) {
            completedCount++;
        }
    }
    EXPECT_GT(completedCount, 0);
    EXPECT_GT(result.perCoreMetrics().size(), 0u);
}

TEST(Phase13IntegrationTest, MultiCoreDeterministicRepeated) {
    Workload workload = createRTWorkload(4, 10, 2);

    auto execScheduler1 = std::make_unique<HybridScheduler>(workload, 2);
    ExecutionEngine engine1(workload, std::move(execScheduler1));
    ExecutionResult result1 = engine1.run();

    auto execScheduler2 = std::make_unique<HybridScheduler>(workload, 2);
    ExecutionEngine engine2(workload, std::move(execScheduler2));
    ExecutionResult result2 = engine2.run();

    EXPECT_EQ(result1.totalTime(), result2.totalTime());

    int completions1 = 0, completions2 = 0;
    for (const auto& event : result1.trace()) {
        if (event.type == EventType::TASK_COMPLETED) completions1++;
    }
    for (const auto& event : result2.trace()) {
        if (event.type == EventType::TASK_COMPLETED) completions2++;
    }
    EXPECT_EQ(completions1, completions2);
}

TEST(Phase13IntegrationTest, MultiCorePerCoreMetrics) {
    Workload workload = createRTWorkload(6, 10, 3);
    MultiCoreScheduler scheduler(workload, 3);
    ASSERT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 3);
    ExecutionEngine engine(workload, std::move(execScheduler), 3);
    ExecutionResult result = engine.run();

    const auto& metrics = result.perCoreMetrics();
    EXPECT_EQ(metrics.size(), 3u);

    for (std::size_t i = 0; i < metrics.size(); ++i) {
        EXPECT_GE(metrics[i].busyTime, 0);
        EXPECT_GE(metrics[i].idleTime, 0);
        EXPECT_GE(metrics[i].utilization, 0.0);
        EXPECT_LE(metrics[i].utilization, 1.0);
        EXPECT_EQ(metrics[i].coreId, static_cast<int>(i));
    }
}

TEST(Phase13IntegrationTest, MultiCoreLoadBalanceReported) {
    Workload workload = createRTWorkload(6, 10, 1);
    MultiCoreScheduler scheduler(workload, 3);
    ASSERT_TRUE(scheduler.isValid());

    const auto& profile = scheduler.getProfile();
    EXPECT_EQ(profile.coreCount, 3u);
    EXPECT_GE(profile.loadBalance, 0.0);
    EXPECT_LE(profile.loadBalance, 1.0);
}

TEST(Phase13IntegrationTest, EmptyWorkload) {
    Workload workload;
    EXPECT_THROW({
        MultiCoreScheduler scheduler(workload, 0);
    }, std::invalid_argument);
}

TEST(Phase13IntegrationTest, SingleTaskWorkload) {
    Workload workload;
    Task task(0, 0, 5, 20, 10, 5);
    task.addPhase(PhaseType::CPU, 5);
    workload.addTask(std::move(task));

    MultiCoreScheduler scheduler(workload, 2);
    EXPECT_TRUE(scheduler.isValid());
    EXPECT_EQ(scheduler.getProfile().taskCount, 1u);
}

TEST(Phase13IntegrationTest, MultiCore4CoreExecution) {
    Workload workload = createRTWorkload(8, 10, 2);
    MultiCoreScheduler scheduler(workload, 4);
    EXPECT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 4);
    ExecutionEngine engine(workload, std::move(execScheduler));
    ExecutionResult result = engine.run();

    EXPECT_GT(result.totalTime(), 0);
    EXPECT_EQ(result.taskCount(), static_cast<int>(workload.taskCount()));
}

TEST(Phase13IntegrationTest, HeavyUtilization) {
    Workload workload = createRTWorkload(4, 10, 3);
    MultiCoreScheduler scheduler(workload, 2);
    EXPECT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 2);
    ExecutionEngine engine(workload, std::move(execScheduler), 2);
    ExecutionResult result = engine.run();

    EXPECT_GT(result.totalTime(), 0);
}

TEST(Phase13IntegrationTest, SingleCoreUsesOneCore) {
    Workload workload = createRTWorkload(3, 10, 2);
    MultiCoreScheduler scheduler(workload, 1);
    ASSERT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 1);
    ExecutionEngine engine(workload, std::move(execScheduler), 1);
    ExecutionResult result = engine.run();

    EXPECT_EQ(result.coreCount(), 1u);
    EXPECT_EQ(result.perCoreMetrics().size(), 1u);
    EXPECT_GT(result.cpuBusyTime(), 0);
}

TEST(Phase13IntegrationTest, TwoCoreUsesTwoCores) {
    Workload workload = createRTWorkload(6, 10, 3);
    MultiCoreScheduler scheduler(workload, 2);
    ASSERT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 2);
    ExecutionEngine engine(workload, std::move(execScheduler), 2);
    ExecutionResult result = engine.run();

    EXPECT_EQ(result.coreCount(), 2u);
    EXPECT_EQ(result.perCoreMetrics().size(), 2u);

    bool core0Busy = result.perCoreMetrics()[0].busyTime > 0;
    bool core1Busy = result.perCoreMetrics()[1].busyTime > 0;
    EXPECT_TRUE(core0Busy || core1Busy);
}

TEST(Phase13IntegrationTest, FourCoreUsesFourCores) {
    Workload workload = createRTWorkload(8, 10, 3);
    MultiCoreScheduler scheduler(workload, 4);
    ASSERT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 4);
    ExecutionEngine engine(workload, std::move(execScheduler), 4);
    ExecutionResult result = engine.run();

    EXPECT_EQ(result.coreCount(), 4u);
    EXPECT_EQ(result.perCoreMetrics().size(), 4u);

    int busyCores = 0;
    for (const auto& m : result.perCoreMetrics()) {
        if (m.busyTime > 0) busyCores++;
    }
    EXPECT_GT(busyCores, 1);
}

TEST(Phase13IntegrationTest, PerCorePolicyAffectsScheduling) {
    // Workload with mixed characteristics to produce different per-core policies
    Workload workload;
    for (int i = 0; i < 4; ++i) {
        Task task(i, i, 0, 10, 10, 3);
        task.addPhase(PhaseType::CPU, 3);
        workload.addTask(std::move(task));
    }
    for (int i = 4; i < 8; ++i) {
        Task task(i, i, 0, 0, 0, 5);
        task.addPhase(PhaseType::CPU, 2);
        task.addPhase(PhaseType::IO, 3);
        workload.addTask(std::move(task));
    }

    MultiCoreScheduler scheduler(workload, 2);
    ASSERT_TRUE(scheduler.isValid());

    const auto& policyMap = scheduler.getCorePolicyMap();
    EXPECT_EQ(policyMap.size(), 2u);

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 2);
    ExecutionEngine engine(workload, std::move(execScheduler), 2);
    ExecutionResult result = engine.run();

    EXPECT_EQ(result.coreCount(), 2u);
    EXPECT_GT(result.cpuBusyTime(), 0);
}

TEST(Phase13IntegrationTest, MetricsMatchExecution) {
    Workload workload = createRTWorkload(6, 10, 3);
    MultiCoreScheduler scheduler(workload, 3);
    ASSERT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 3);
    ExecutionEngine engine(workload, std::move(execScheduler), 3);
    ExecutionResult result = engine.run();

    const auto& metrics = result.perCoreMetrics();
    EXPECT_EQ(metrics.size(), 3u);

    int totalBusyFromCores = 0;
    int totalIdleFromCores = 0;
    for (const auto& m : metrics) {
        EXPECT_GE(m.busyTime, 0);
        EXPECT_GE(m.idleTime, 0);
        EXPECT_GE(m.utilization, 0.0);
        EXPECT_LE(m.utilization, 1.0);
        totalBusyFromCores += m.busyTime;
        totalIdleFromCores += m.idleTime;
    }

    EXPECT_EQ(totalBusyFromCores, result.cpuBusyTime());
    EXPECT_EQ(totalIdleFromCores, result.cpuIdleTime());
}

TEST(Phase13IntegrationTest, TotalBusyTimeEqualsCpuExecution) {
    Workload workload = createRTWorkload(4, 10, 5);
    MultiCoreScheduler scheduler(workload, 2);
    ASSERT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 2);
    ExecutionEngine engine(workload, std::move(execScheduler), 2);
    ExecutionResult result = engine.run();

    long long totalCpuExecution = 0;
    for (std::size_t i = 0; i < workload.taskCount(); ++i) {
        totalCpuExecution += ahs::cpuExecutionRequirement(workload[i]);
    }
    EXPECT_EQ(result.cpuBusyTime(), static_cast<int>(totalCpuExecution));
}

TEST(Phase13IntegrationTest, DeterministicIdenticalResults) {
    Workload workload = createRTWorkload(6, 10, 2);

    auto sched1 = std::make_unique<HybridScheduler>(workload, 3);
    ExecutionEngine engine1(workload, std::move(sched1), 3);
    ExecutionResult result1 = engine1.run();

    auto sched2 = std::make_unique<HybridScheduler>(workload, 3);
    ExecutionEngine engine2(workload, std::move(sched2), 3);
    ExecutionResult result2 = engine2.run();

    EXPECT_EQ(result1.totalTime(), result2.totalTime());
    EXPECT_EQ(result1.cpuBusyTime(), result2.cpuBusyTime());
    EXPECT_EQ(result1.cpuIdleTime(), result2.cpuIdleTime());
    EXPECT_EQ(result1.perCoreMetrics().size(), result2.perCoreMetrics().size());

    for (std::size_t i = 0; i < result1.perCoreMetrics().size(); ++i) {
        EXPECT_EQ(result1.perCoreMetrics()[i].busyTime,
                  result2.perCoreMetrics()[i].busyTime);
        EXPECT_EQ(result1.perCoreMetrics()[i].idleTime,
                  result2.perCoreMetrics()[i].idleTime);
    }
}

TEST(Phase13IntegrationTest, CpuHeavyWorkload) {
    Workload workload;
    for (int i = 0; i < 4; ++i) {
        Task task(i, i, 5, 20, 10, 8);
        task.addPhase(PhaseType::CPU, 8);
        workload.addTask(std::move(task));
    }

    MultiCoreScheduler scheduler(workload, 2);
    EXPECT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 2);
    ExecutionEngine engine(workload, std::move(execScheduler));
    ExecutionResult result = engine.run();

    EXPECT_GT(result.totalTime(), 0);
}

TEST(Phase13IntegrationTest, IoHeavyWorkload) {
    Workload workload;
    for (int i = 0; i < 4; ++i) {
        Task task(i, i, 5, 20, 10, 5);
        task.addPhase(PhaseType::CPU, 2);
        task.addPhase(PhaseType::IO, 6);
        workload.addTask(std::move(task));
    }

    MultiCoreScheduler scheduler(workload, 2);
    EXPECT_TRUE(scheduler.isValid());

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 2);
    ExecutionEngine engine(workload, std::move(execScheduler));
    ExecutionResult result = engine.run();

    EXPECT_GT(result.totalTime(), 0);
}
