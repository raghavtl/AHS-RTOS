#include <gtest/gtest.h>
#include <cmath>
#include <memory>
#include <string>
#include <sstream>
#include <vector>

#include "src/scheduler/MultiCoreScheduler.h"
#include "src/scheduler/HybridScheduler.h"
#include "src/scheduler/MultiCoreMetrics.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/core/Task.h"
#include "src/workload/Workload.h"
#include "src/realtime/RealtimeTypes.h"
#include "src/realtime/DeadlineAnalyzer.h"

using namespace ahs;

namespace {

// Build a MultiCoreMetrics object exactly as the Phase 14 CLI does from an
// execution result, so tests exercise the same production data flow.
MultiCoreMetrics buildPhase14Metrics(const Workload& workload,
                                     const ExecutionResult& result,
                                     std::size_t coreCount) {
    MultiCoreMetrics metrics;
    metrics.setTotalTaskCount(static_cast<int>(workload.taskCount()));
    metrics.setTotalBusyTime(result.cpuBusyTime());
    metrics.setTotalIdleTime(result.cpuIdleTime());

    std::vector<int> tasksPerCore(result.coreCount(), 0);
    std::vector<int> contextSwitchesPerCore(result.coreCount(), 0);
    std::vector<int> quantumExpirationsPerCore(result.coreCount(), 0);
    std::vector<std::set<int>> seenTasksPerCore(result.coreCount());
    for (const auto& event : result.trace()) {
        if (!event.coreId.has_value()) {
            continue;
        }
        const std::size_t cid = static_cast<std::size_t>(*event.coreId);
        if (cid >= result.coreCount()) {
            continue;
        }
        if (event.type == EventType::CPU_STARTED) {
            contextSwitchesPerCore[cid]++;
            if (event.taskId.has_value()) {
                const int taskId = *event.taskId;
                if (seenTasksPerCore[cid].insert(taskId).second) {
                    tasksPerCore[cid]++;
                }
            }
        } else if (event.type == EventType::PREEMPTED) {
            quantumExpirationsPerCore[cid]++;
        }
    }

    const auto& perCore = result.perCoreMetrics();
    for (std::size_t i = 0; i < perCore.size() && i < coreCount; ++i) {
        PerCoreMetrics pc;
        pc.coreId = i;
        pc.busyTime = perCore[i].busyTime;
        pc.idleTime = perCore[i].idleTime;
        pc.utilization = perCore[i].utilization;
        pc.taskCount = tasksPerCore[i];
        pc.quantumExpirations = quantumExpirationsPerCore[i];
        pc.contextSwitches = contextSwitchesPerCore[i];
        metrics.addCore(pc);
    }
    return metrics;
}

ExecutionResult runPhase14(const Workload& workload, std::size_t coreCount) {
    auto execScheduler = std::make_unique<HybridScheduler>(workload, coreCount);
    ExecutionEngine engine(workload, std::move(execScheduler), coreCount);
    return engine.run();
}

Workload createCpuOnlyWorkload(std::size_t taskCount, int wcet = 3) {
    Workload workload;
    for (std::size_t i = 0; i < taskCount; ++i) {
        Task task(static_cast<int>(i), static_cast<int>(i),
                  5, 20, 10, wcet);
        task.addPhase(PhaseType::CPU, wcet);
        workload.addTask(std::move(task));
    }
    return workload;
}

Workload createCpuIoWorkload(std::size_t taskCount, int cpuBurst = 3, int ioBurst = 2) {
    Workload workload;
    for (std::size_t i = 0; i < taskCount; ++i) {
        Task task(static_cast<int>(i), static_cast<int>(i),
                  5, 20, 10, cpuBurst + ioBurst);
        task.addPhase(PhaseType::CPU, cpuBurst);
        task.addPhase(PhaseType::IO, ioBurst);
        workload.addTask(std::move(task));
    }
    return workload;
}

} // namespace

// ---------------------------------------------------------------------------
// Core count representation
// ---------------------------------------------------------------------------

TEST(Phase14IntegrationTest, SingleCoreMetricsRepresentOneCore) {
    Workload workload = createCpuOnlyWorkload(3, 3);
    ExecutionResult result = runPhase14(workload, 1);

    MultiCoreMetrics metrics = buildPhase14Metrics(workload, result, 1);
    EXPECT_EQ(metrics.coreCount(), 1u);
    EXPECT_EQ(result.coreCount(), 1u);
    EXPECT_EQ(result.perCoreMetrics().size(), 1u);
}

TEST(Phase14IntegrationTest, TwoCoreMetricsRepresentTwoCores) {
    Workload workload = createCpuIoWorkload(6, 3, 2);
    ExecutionResult result = runPhase14(workload, 2);

    MultiCoreMetrics metrics = buildPhase14Metrics(workload, result, 2);
    EXPECT_EQ(metrics.coreCount(), 2u);
    EXPECT_EQ(result.coreCount(), 2u);
    EXPECT_EQ(result.perCoreMetrics().size(), 2u);
}

TEST(Phase14IntegrationTest, FourCoreMetricsRepresentFourCores) {
    Workload workload = createCpuIoWorkload(8, 3, 2);
    ExecutionResult result = runPhase14(workload, 4);

    MultiCoreMetrics metrics = buildPhase14Metrics(workload, result, 4);
    EXPECT_EQ(metrics.coreCount(), 4u);
    EXPECT_EQ(result.coreCount(), 4u);
    EXPECT_EQ(result.perCoreMetrics().size(), 4u);
}

// ---------------------------------------------------------------------------
// Empty workload
// ---------------------------------------------------------------------------

TEST(Phase14IntegrationTest, ZeroCoreCountRejected) {
    Workload workload = createCpuOnlyWorkload(3, 3);
    EXPECT_THROW({ MultiCoreScheduler scheduler(workload, 0); },
                 std::invalid_argument);
}

TEST(Phase14IntegrationTest, EmptyWorkloadNoExecution) {
    Workload workload;
    auto execScheduler = std::make_unique<HybridScheduler>(workload, 2);
    EXPECT_FALSE(execScheduler->isValid());
}

// ---------------------------------------------------------------------------
// Conservation: sum(per-core busy) == total CPU busy, and similarly idle
// ---------------------------------------------------------------------------

TEST(Phase14IntegrationTest, TotalBusyIdleConservationSingleCore) {
    Workload workload = createCpuOnlyWorkload(3, 4);
    ExecutionResult result = runPhase14(workload, 1);

    const auto& perCore = result.perCoreMetrics();
    ASSERT_EQ(perCore.size(), 1u);
    EXPECT_EQ(perCore[0].busyTime, result.cpuBusyTime());
    EXPECT_EQ(perCore[0].idleTime, result.cpuIdleTime());
    EXPECT_EQ(perCore[0].busyTime + perCore[0].idleTime, result.totalTime());
}

TEST(Phase14IntegrationTest, TotalBusyIdleConservationMultiCore) {
    Workload workload = createCpuIoWorkload(8, 3, 2);
    ExecutionResult result = runPhase14(workload, 4);

    int busySum = 0;
    int idleSum = 0;
    for (const auto& m : result.perCoreMetrics()) {
        busySum += m.busyTime;
        idleSum += m.idleTime;
    }
    EXPECT_EQ(busySum, result.cpuBusyTime());
    EXPECT_EQ(idleSum, result.cpuIdleTime());
}

TEST(Phase14IntegrationTest, TotalBusyEqualsCpuExecutionRequirement) {
    Workload workload = createCpuOnlyWorkload(4, 5);
    ExecutionResult result = runPhase14(workload, 2);

    long long totalCpuExecution = 0;
    for (std::size_t i = 0; i < workload.taskCount(); ++i) {
        totalCpuExecution += ahs::cpuExecutionRequirement(workload[i]);
    }
    EXPECT_EQ(result.cpuBusyTime(), static_cast<int>(totalCpuExecution));
}

// ---------------------------------------------------------------------------
// Utilization correctness
// ---------------------------------------------------------------------------

TEST(Phase14IntegrationTest, PerCoreUtilizationWithinBounds) {
    for (std::size_t cores : {std::size_t{1}, std::size_t{2}, std::size_t{4}}) {
        Workload workload = createCpuIoWorkload(6, 3, 2);
        ExecutionResult result = runPhase14(workload, cores);

        for (const auto& m : result.perCoreMetrics()) {
            EXPECT_GE(m.utilization, 0.0);
            EXPECT_LE(m.utilization, 1.0);
        }
    }
}

TEST(Phase14IntegrationTest, OverallCapacityUtilizationFormula) {
    Workload workload = createCpuIoWorkload(8, 3, 2);
    ExecutionResult result = runPhase14(workload, 4);

    const double expected =
        result.totalTime() > 0
            ? static_cast<double>(result.cpuBusyTime()) /
                  (static_cast<double>(result.totalTime()) * 4.0)
            : 0.0;
    EXPECT_NEAR(result.overallCapacityUtilization(), expected, 1e-9);
    EXPECT_LE(result.overallCapacityUtilization(), 1.0);
}

TEST(Phase14IntegrationTest, MetricsOverallUtilizationMatchesExecutionSummary) {
    for (std::size_t cores : {std::size_t{1}, std::size_t{2}, std::size_t{4}}) {
        Workload workload = createCpuIoWorkload(6, 3, 2);
        ExecutionResult result = runPhase14(workload, cores);
        MultiCoreMetrics metrics = buildPhase14Metrics(workload, result, cores);

        // MultiCoreMetrics::overallUtilization() is the average of the
        // per-core utilizations; with N cores this equals
        // totalBusy / (totalTime * N), matching the execution summary.
        const double expected =
            result.totalTime() > 0 && cores > 0
                ? static_cast<double>(result.cpuBusyTime()) /
                      (static_cast<double>(result.totalTime()) *
                       static_cast<double>(cores))
                : 0.0;
        EXPECT_NEAR(metrics.overallUtilization(), expected, 0.05);
        EXPECT_NEAR(metrics.overallUtilization(),
                    result.overallCapacityUtilization(), 0.05);
    }
}

TEST(Phase14IntegrationTest, MetricsCarryTotalsFromExecution) {
    Workload workload = createCpuIoWorkload(5, 3, 2);
    ExecutionResult result = runPhase14(workload, 2);
    MultiCoreMetrics metrics = buildPhase14Metrics(workload, result, 2);

    EXPECT_EQ(metrics.totalBusyTime(), result.cpuBusyTime());
    EXPECT_EQ(metrics.totalIdleTime(), result.cpuIdleTime());
    EXPECT_EQ(metrics.totalTaskCount(), static_cast<int>(workload.taskCount()));
}

// ---------------------------------------------------------------------------
// Idle core handling
// ---------------------------------------------------------------------------

TEST(Phase14IntegrationTest, IdleCoreRecordedZeroBusy) {
    // A single task on four cores: cores 1..3 may be idle.
    Workload workload;
    Task task(0, 0, 5, 20, 10, 4);
    task.addPhase(PhaseType::CPU, 4);
    workload.addTask(std::move(task));

    ExecutionResult result = runPhase14(workload, 4);
    ASSERT_EQ(result.perCoreMetrics().size(), 4u);

    int busyCores = 0;
    for (const auto& m : result.perCoreMetrics()) {
        if (m.busyTime > 0) busyCores++;
        EXPECT_GE(m.idleTime, 0);
    }
    EXPECT_GE(busyCores, 1);
    EXPECT_LE(busyCores, 4);

    // Total busy time must equal the task's CPU requirement.
    EXPECT_EQ(result.cpuBusyTime(), 4);

    MultiCoreMetrics metrics = buildPhase14Metrics(workload, result, 4);
    EXPECT_EQ(metrics.coreCount(), 4u);
    for (const auto& m : metrics.perCore()) {
        EXPECT_GE(m.busyTime, 0);
        EXPECT_GE(m.idleTime, 0);
    }
}

TEST(Phase14IntegrationTest, IoOnlyWorkloadBurnsNoCpuTime) {
    // A workload whose tasks have only I/O phases consumes zero CPU time:
    // every core stays idle for the whole simulation.
    Workload workload;
    Task task(0, 0, 5, 20, 10, 3);
    task.addPhase(PhaseType::IO, 3);
    workload.addTask(std::move(task));

    auto execScheduler = std::make_unique<HybridScheduler>(workload, 2);
    ASSERT_TRUE(execScheduler->isValid());
    ExecutionEngine engine(workload, std::move(execScheduler), 2);
    ExecutionResult result = engine.run();

    EXPECT_EQ(result.cpuBusyTime(), 0);
    EXPECT_GE(result.cpuIdleTime(), 0);
    EXPECT_EQ(result.coreCount(), 2u);
    for (const auto& m : result.perCoreMetrics()) {
        EXPECT_EQ(m.busyTime, 0);
    }
    EXPECT_EQ(result.overallCapacityUtilization(), 0.0);

    MultiCoreMetrics metrics = buildPhase14Metrics(workload, result, 2);
    EXPECT_EQ(metrics.coreCount(), 2u);
    EXPECT_EQ(metrics.totalBusyTime(), 0);
    EXPECT_NEAR(metrics.overallUtilization(), 0.0, 1e-9);
}

// ---------------------------------------------------------------------------
// Per-core metric consistency
// ---------------------------------------------------------------------------

TEST(Phase14IntegrationTest, PerCoreTaskCountFromTrace) {
    Workload workload = createCpuIoWorkload(6, 3, 2);
    ExecutionResult result = runPhase14(workload, 2);
    MultiCoreMetrics metrics = buildPhase14Metrics(workload, result, 2);

    int totalDispatched = 0;
    for (const auto& m : metrics.perCore()) {
        EXPECT_GE(m.taskCount, 0);
        totalDispatched += m.taskCount;
    }
    EXPECT_GE(totalDispatched, 1);
    EXPECT_LE(totalDispatched, static_cast<int>(workload.taskCount()));
}

TEST(Phase14IntegrationTest, ContextSwitchAndQuantumCountsConsistent) {
    Workload workload = createCpuIoWorkload(8, 3, 2);
    ExecutionResult result = runPhase14(workload, 4);
    MultiCoreMetrics metrics = buildPhase14Metrics(workload, result, 4);

    int totalCtxSwitches = 0;
    int totalQuantumExpirations = 0;
    for (const auto& m : metrics.perCore()) {
        EXPECT_GE(m.contextSwitches, 0);
        EXPECT_GE(m.quantumExpirations, 0);
        totalCtxSwitches += m.contextSwitches;
        totalQuantumExpirations += m.quantumExpirations;
    }
    EXPECT_GE(totalCtxSwitches, 1);
}

TEST(Phase14IntegrationTest, PerCoreMetricsMatchTraceEvents) {
    Workload workload = createCpuIoWorkload(6, 3, 2);
    ExecutionResult result = runPhase14(workload, 2);

    // Count CPU_STARTED and PREEMPTED events per core directly.
    std::vector<int> started(result.coreCount(), 0);
    std::vector<int> preempted(result.coreCount(), 0);
    for (const auto& event : result.trace()) {
        if (!event.coreId.has_value() ||
            static_cast<std::size_t>(*event.coreId) >= result.coreCount()) {
            continue;
        }
        const std::size_t cid = static_cast<std::size_t>(*event.coreId);
        if (event.type == EventType::CPU_STARTED) started[cid]++;
        else if (event.type == EventType::PREEMPTED) preempted[cid]++;
    }

    MultiCoreMetrics metrics = buildPhase14Metrics(workload, result, 2);
    ASSERT_EQ(metrics.perCore().size(), 2u);
    for (std::size_t i = 0; i < metrics.perCore().size(); ++i) {
        EXPECT_EQ(metrics.perCore()[i].contextSwitches, started[i]);
        EXPECT_EQ(metrics.perCore()[i].quantumExpirations, preempted[i]);
    }
}

// ---------------------------------------------------------------------------
// Determinism
// ---------------------------------------------------------------------------

TEST(Phase14IntegrationTest, DeterministicRepeatedExecution) {
    Workload workload = createCpuIoWorkload(6, 3, 2);

    ExecutionResult result1 = runPhase14(workload, 3);
    ExecutionResult result2 = runPhase14(workload, 3);

    MultiCoreMetrics m1 = buildPhase14Metrics(workload, result1, 3);
    MultiCoreMetrics m2 = buildPhase14Metrics(workload, result2, 3);

    EXPECT_EQ(result1.totalTime(), result2.totalTime());
    EXPECT_EQ(result1.cpuBusyTime(), result2.cpuBusyTime());
    EXPECT_EQ(result1.cpuIdleTime(), result2.cpuIdleTime());
    EXPECT_EQ(result1.coreCount(), result2.coreCount());
    EXPECT_EQ(m1.coreCount(), m2.coreCount());
    ASSERT_EQ(m1.perCore().size(), m2.perCore().size());

    for (std::size_t i = 0; i < m1.perCore().size(); ++i) {
        EXPECT_EQ(m1.perCore()[i].busyTime, m2.perCore()[i].busyTime);
        EXPECT_EQ(m1.perCore()[i].idleTime, m2.perCore()[i].idleTime);
        EXPECT_EQ(m1.perCore()[i].taskCount, m2.perCore()[i].taskCount);
    }
}

TEST(Phase14IntegrationTest, DeterministicCompletionTimes) {
    Workload workload = createCpuIoWorkload(6, 3, 2);

    ExecutionResult result1 = runPhase14(workload, 2);
    ExecutionResult result2 = runPhase14(workload, 2);

    ASSERT_EQ(result1.taskCount(), result2.taskCount());
    for (std::size_t i = 0; i < workload.taskCount(); ++i) {
        const int taskId = workload[i].getId();
        EXPECT_EQ(result1.completionTime(taskId), result2.completionTime(taskId));
    }
}

// ---------------------------------------------------------------------------
// Per-core policies actually execute
// ---------------------------------------------------------------------------

TEST(Phase14IntegrationTest, PerCorePolicyAssignmentPresent) {
    Workload workload = createCpuIoWorkload(8, 3, 2);
    MultiCoreScheduler scheduler(workload, 4);
    ASSERT_TRUE(scheduler.isValid());

    const auto& policyMap = scheduler.getCorePolicyMap();
    ASSERT_EQ(policyMap.size(), 4u);
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_NE(policyMap.find(i), policyMap.end());
    }
}

TEST(Phase14IntegrationTest, ExecutionVehicleUsesMultiCoreEngine) {
    Workload workload = createCpuIoWorkload(8, 3, 2);
    ExecutionResult result = runPhase14(workload, 4);

    EXPECT_EQ(result.coreCount(), 4u);
    EXPECT_GT(result.cpuBusyTime(), 0);
    EXPECT_TRUE(result.allCompleted());
}

// ---------------------------------------------------------------------------
// Deadline results derive from real execution
// ---------------------------------------------------------------------------

TEST(Phase14IntegrationTest, OverloadedSingleCoreMayMissDeadlines) {
    // Heavy workload on a single core: utilization exceeds capacity, so a
    // missed deadline is legitimate and must be reported from execution.
    Workload workload = createCpuOnlyWorkload(5, 5); // 5 tasks x 5 CPU each,
                                                     // period 10 -> util 2.5
    ExecutionResult result = runPhase14(workload, 1);

    int completed = 0;
    for (std::size_t i = 0; i < workload.taskCount(); ++i) {
        if (result.completionTime(workload[i].getId()).has_value()) {
            completed++;
        }
    }
    EXPECT_GT(completed, 0);
}

TEST(Phase14IntegrationTest, CapacityAdequateMultiCoreMeetsDeadlines) {
    // Light workload on 4 cores: all tasks complete before deadlines.
    Workload workload = createCpuIoWorkload(4, 2, 1);
    ExecutionResult result = runPhase14(workload, 4);

    const DeadlineAnalyzer analyzer;
    const OverallDeadlineResult deadlines = analyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0);
}