#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <sstream>
#include <vector>

#include "src/scheduler/MultiCoreScheduler.h"
#include "src/scheduler/HybridScheduler.h"
#include "src/scheduler/HybridSchedulerTypes.h"
#include "src/scheduler/MultiCoreMetrics.h"
#include "src/scheduler/LoadBalancer.h"
#include "src/scheduler/RoundRobinScheduler.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/core/Task.h"
#include "src/workload/Workload.h"
#include "src/realtime/RealtimeTypes.h"
#include "src/realtime/DeadlineAnalyzer.h"

using namespace ahs;

namespace {

// Run the Phase 15 execution path: HybridScheduler + adaptive balancing.
ExecutionResult runPhase15(const Workload& workload, std::size_t coreCount) {
    auto execScheduler = std::make_unique<HybridScheduler>(workload, coreCount);
    ExecutionEngine engine(workload, std::move(execScheduler), coreCount,
                           /* enableAdaptiveBalancing = */ true);
    return engine.run();
}

// Run the same workload with a specific scheduler and adaptive balancing.
ExecutionResult runPhase15With(const Workload& workload,
                               std::size_t coreCount,
                               std::unique_ptr<Scheduler> scheduler) {
    ExecutionEngine engine(workload, std::move(scheduler), coreCount,
                           /* enableAdaptiveBalancing = */ true);
    return engine.run();
}

// Run WITHOUT adaptive balancing (Phase 14 baseline) for regression checks.
ExecutionResult runBaseline(const Workload& workload, std::size_t coreCount) {
    auto execScheduler = std::make_unique<HybridScheduler>(workload, coreCount);
    ExecutionEngine engine(workload, std::move(execScheduler), coreCount);
    return engine.run();
}

std::size_t countEvents(const ExecutionResult& result, EventType type) {
    std::size_t count = 0;
    for (const auto& event : result.trace()) {
        if (event.type == type) {
            count++;
        }
    }
    return count;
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

long long totalCpuRequirement(const Workload& workload) {
    long long total = 0;
    for (std::size_t i = 0; i < workload.taskCount(); ++i) {
        total += cpuExecutionRequirement(workload[i]);
    }
    return total;
}

bool tracesEqual(const ExecutionResult& a, const ExecutionResult& b) {
    if (a.trace().size() != b.trace().size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.trace().size(); ++i) {
        const auto& ea = a.trace()[i];
        const auto& eb = b.trace()[i];
        if (ea.taskId != eb.taskId || ea.type != eb.type ||
            ea.startTime != eb.startTime || ea.endTime != eb.endTime ||
            ea.state != eb.state || ea.coreId != eb.coreId ||
            ea.targetCoreId != eb.targetCoreId) {
            return false;
        }
    }
    return true;
}

} // namespace

// ---------------------------------------------------------------------------
// Single-core behavior
// ---------------------------------------------------------------------------

TEST(Phase15IntegrationTest, SingleCoreNoBalancingEvents) {
    Workload workload = createCpuOnlyWorkload(3, 3);
    const ExecutionResult result = runPhase15(workload, 1);

    EXPECT_EQ(result.coreCount(), 1u);
    EXPECT_EQ(countEvents(result, EventType::TASK_MIGRATED), 0u);
    EXPECT_EQ(countEvents(result, EventType::TASK_STOLEN), 0u);
    EXPECT_EQ(result.totalMigrations(), 0);
    EXPECT_EQ(result.totalSteals(), 0);
    EXPECT_EQ(result.cpuBusyTime(), 9);
    EXPECT_TRUE(result.allCompleted());
}

TEST(Phase15IntegrationTest, SingleCoreConservationPreserved) {
    Workload workload = createCpuIoWorkload(4, 3, 2);
    const ExecutionResult result = runPhase15(workload, 1);

    EXPECT_EQ(result.cpuBusyTime(), static_cast<int>(totalCpuRequirement(workload)));
    EXPECT_EQ(result.cpuBusyTime() + result.cpuIdleTime(), result.coreCount() *
                                                             static_cast<std::size_t>(result.totalTime()));
    EXPECT_TRUE(result.allCompleted());
}

// ---------------------------------------------------------------------------
// Balanced workload: no migration, no stealing
// ---------------------------------------------------------------------------

TEST(Phase15IntegrationTest, BalancedWorkloadNoBalancingActions) {
    // Two cores receive exactly 10 queued CPU units each: no imbalance, and
    // every core has its own work so no stealing occurs.
    Workload workload;
    for (int id : {1, 2, 3, 4}) {
        Task task(id, 0, 5, 20, 10, 5);
        task.addPhase(PhaseType::CPU, 5);
        workload.addTask(std::move(task));
    }

    const ExecutionResult result = runPhase15(workload, 2);

    EXPECT_EQ(countEvents(result, EventType::TASK_MIGRATED), 0u);
    EXPECT_EQ(countEvents(result, EventType::TASK_STOLEN), 0u);
    EXPECT_EQ(result.totalMigrations(), 0);
    EXPECT_EQ(result.totalSteals(), 0);
    EXPECT_EQ(result.cpuBusyTime(), 20);
    EXPECT_TRUE(result.allCompleted());
}

TEST(Phase15IntegrationTest, EveryCoreWithOwnWorkPreventsStealing) {
    // Three cores, one task each: no core is empty, stealing never triggers.
    Workload workload;
    for (int id : {1, 2, 3}) {
        Task task(id, 0, 5, 20, 10, 5);
        task.addPhase(PhaseType::CPU, 5);
        workload.addTask(std::move(task));
    }

    const ExecutionResult result = runPhase15(workload, 3);

    EXPECT_EQ(countEvents(result, EventType::TASK_STOLEN), 0u);
    EXPECT_EQ(result.totalSteals(), 0);
    EXPECT_EQ(result.cpuBusyTime(), 15);
    EXPECT_TRUE(result.allCompleted());
}

// ---------------------------------------------------------------------------
// Imbalanced workload: genuine migration
// ---------------------------------------------------------------------------

TEST(Phase15IntegrationTest, ImbalancedWorkloadMigratesQueuedTasks) {
    // Task IDs 0, 4, 8 all place onto core 0 (id % 4 == 0): 30 queued units
    // on one core, 0 on the others. The balancing pass must migrate tasks.
    Workload workload;
    for (int id : {0, 4, 8}) {
        Task task(id, 0, 5, 60, 60, 10);
        task.addPhase(PhaseType::CPU, 10);
        workload.addTask(std::move(task));
    }

    const ExecutionResult result = runPhase15(workload, 4);

    EXPECT_EQ(result.totalMigrations(), 2);
    EXPECT_EQ(result.totalSteals(), 0);
    EXPECT_EQ(countEvents(result, EventType::TASK_MIGRATED), 2u);
    EXPECT_EQ(countEvents(result, EventType::TASK_STOLEN), 0u);

    // Exactly two tasks left core 0, one reached core 1 and one core 2.
    EXPECT_EQ(result.migrationsPerCore()[1], 1);
    EXPECT_EQ(result.migrationsPerCore()[2], 1);
    EXPECT_EQ(result.migrationsPerCore()[0], 0);

    // Conservation: execution equals the total CPU requirement.
    EXPECT_EQ(result.cpuBusyTime(), 30);
    EXPECT_TRUE(result.allCompleted());
    for (int id : {0, 4, 8}) {
        EXPECT_EQ(result.completionTime(id), 10);
    }
}

TEST(Phase15IntegrationTest, MigrationEventsCarrySourceAndTargetCores) {
    Workload workload;
    for (int id : {0, 4, 8}) {
        Task task(id, 0, 5, 60, 60, 10);
        task.addPhase(PhaseType::CPU, 10);
        workload.addTask(std::move(task));
    }

    const ExecutionResult result = runPhase15(workload, 4);

    for (const auto& event : result.trace()) {
        if (event.type != EventType::TASK_MIGRATED) {
            continue;
        }
        ASSERT_TRUE(event.coreId.has_value());
        ASSERT_TRUE(event.targetCoreId.has_value());
        ASSERT_TRUE(event.taskId.has_value());
        EXPECT_EQ(*event.coreId, 0);              // source: core 0
        EXPECT_TRUE(*event.targetCoreId == 1 ||
                    *event.targetCoreId == 2);    // destination
        EXPECT_EQ(event.state, TaskState::READY);
    }
}

TEST(Phase15IntegrationTest, MigratedTasksExecuteOnDestinationCore) {
    Workload workload;
    for (int id : {0, 4, 8}) {
        Task task(id, 0, 5, 60, 60, 10);
        task.addPhase(PhaseType::CPU, 10);
        workload.addTask(std::move(task));
    }

    const ExecutionResult result = runPhase15(workload, 4);

    // After migration, T0 executes on core 1, T4 on core 2, T8 on core 0.
    std::map<int, int> coreOf;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED && event.taskId.has_value() &&
            event.coreId.has_value()) {
            coreOf[*event.taskId] = *event.coreId;
        }
    }
    ASSERT_EQ(coreOf.size(), 3u);
    EXPECT_EQ(coreOf[0], 1);
    EXPECT_EQ(coreOf[4], 2);
    EXPECT_EQ(coreOf[8], 0);
}

TEST(Phase15IntegrationTest, NoTaskExecutionDuplicationAfterMigration) {
    // Single-phase tasks: each task must be dispatched exactly once, i.e.
    // its CPU_STARTED count equals its number of CPU phases. A duplication
    // or lost task would break this invariant.
    Workload workload;
    for (int id : {0, 4, 8}) {
        Task task(id, 0, 5, 60, 60, 10);
        task.addPhase(PhaseType::CPU, 10);
        workload.addTask(std::move(task));
    }

    const ExecutionResult result = runPhase15(workload, 4);

    std::map<int, int> startedCount;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED && event.taskId.has_value()) {
            startedCount[*event.taskId]++;
        }
    }
    EXPECT_EQ(startedCount.size(), 3u);
    for (const auto& [id, phases] : startedCount) {
        EXPECT_EQ(phases, 1) << "task " << id << " executed more than once";
    }
}

// ---------------------------------------------------------------------------
// Work stealing
// ---------------------------------------------------------------------------

TEST(Phase15IntegrationTest, IdleCoreStealsFromBusyOwner) {
    // Both IDs are initially owned by core 1. At tick 1 the owner has
    // 3 running ticks and an 8-tick queued task. Moving the queued task
    // would overshoot the balance, but an idle core can take the work.
    Workload workload;
    Task running(1, 0);
    running.addPhase(PhaseType::CPU, 4);
    workload.addTask(std::move(running));
    Task queued(5, 1);
    queued.addPhase(PhaseType::CPU, 8);
    workload.addTask(std::move(queued));

    const ExecutionResult result = runPhase15(workload, 4);

    EXPECT_EQ(result.totalMigrations(), 0);
    EXPECT_EQ(result.totalSteals(), 1);
    EXPECT_EQ(result.stealsPerCore()[0], 1);
    EXPECT_EQ(result.cpuBusyTime(), 12);
    EXPECT_EQ(result.completionTime(1), 4);
    EXPECT_EQ(result.completionTime(5), 9);
    const auto stolen = std::find_if(result.trace().begin(), result.trace().end(), [](const TraceEvent& event) {
        return event.type == EventType::TASK_STOLEN;
    });
    ASSERT_NE(stolen, result.trace().end());
    EXPECT_EQ(stolen->taskId, 5);
    EXPECT_EQ(stolen->startTime, 1);
    EXPECT_EQ(stolen->state, TaskState::READY);
    EXPECT_EQ(stolen->coreId, 1);
    EXPECT_EQ(stolen->targetCoreId, 0);
}

TEST(Phase15IntegrationTest, MoreCoresThanTasksStillCorrect) {
    Workload workload;
    Task task(1, 0, 5, 20, 10, 6);
    task.addPhase(PhaseType::CPU, 6);
    workload.addTask(std::move(task));

    const ExecutionResult result = runPhase15(workload, 8);

    ASSERT_EQ(result.coreCount(), 8u);
    EXPECT_EQ(result.totalSteals(), 0);
    EXPECT_EQ(result.perCoreMetrics()[1].busyTime, 6);
    EXPECT_EQ(result.totalMigrations(), 0);
    EXPECT_EQ(result.cpuBusyTime(), 6);
    EXPECT_TRUE(result.allCompleted());
}

TEST(Phase15IntegrationTest, NoStealingWhenNoReadyWorkExists) {
    // All cores busy with their own tasks: nothing to steal, no events.
    Workload workload;
    for (int id : {1, 2, 3}) {
        Task task(id, 0, 5, 20, 10, 5);
        task.addPhase(PhaseType::CPU, 5);
        workload.addTask(std::move(task));
    }

    const ExecutionResult result = runPhase15(workload, 3);

    EXPECT_EQ(result.totalSteals(), 0);
    EXPECT_EQ(result.totalMigrations(), 0);
    EXPECT_TRUE(result.balancingDecisions().empty());
}

// ---------------------------------------------------------------------------
// Task state transitions: I/O return and preemption
// ---------------------------------------------------------------------------

TEST(Phase15IntegrationTest, IoReturnIsQueuedToOwnedCore) {
    // T1 (CPU 4, IO 4, CPU 4) on core 1; T2 (CPU 12) on core 0. T1's I/O
    // completion returns it to core 1's queue; totals must be conserved.
    Workload workload;
    Task t1(1, 0, 5, 20, 10, 8);
    t1.addPhase(PhaseType::CPU, 4);
    t1.addPhase(PhaseType::IO, 4);
    t1.addPhase(PhaseType::CPU, 4);
    workload.addTask(std::move(t1));
    Task t2(2, 0, 5, 20, 10, 12);
    t2.addPhase(PhaseType::CPU, 12);
    workload.addTask(std::move(t2));

    const ExecutionResult result = runPhase15(workload, 2);

    EXPECT_EQ(result.totalMigrations(), 0);
    EXPECT_EQ(result.totalSteals(), 0);
    EXPECT_EQ(result.cpuBusyTime(), 20);
    EXPECT_EQ(result.completionTime(1), 12);
    EXPECT_EQ(result.completionTime(2), 12);

    const auto& perCore = result.perCoreMetrics();
    ASSERT_EQ(perCore.size(), 2u);
    EXPECT_EQ(perCore[0].busyTime, 12); // T2 on core 0
    EXPECT_EQ(perCore[1].busyTime, 8);  // T1 on core 1
}

TEST(Phase15IntegrationTest, PreemptedTasksRejoinOwningCoreQueuesAndBalance) {
    // Round-robin quantum 2; tasks 1, 3, 5 all place on core 1. The balancing
    // pass migrates T1 at t=0 and, after the t=2 preemptions, migrates T3
    // (2 * remaining == difference, exactly balancing both queues). No steal
    // is needed; each preempted task returns to its owning core's queue.
    Workload workload;
    for (int id : {1, 3, 5}) {
        Task task(id, 0, 5, 20, 10, 4);
        task.addPhase(PhaseType::CPU, 4);
        workload.addTask(std::move(task));
    }

    const ExecutionResult result =
        runPhase15With(workload, 2, std::make_unique<RoundRobinScheduler>(2));

    EXPECT_EQ(result.totalMigrations(), 2);
    EXPECT_EQ(result.totalSteals(), 0);
    EXPECT_EQ(countEvents(result, EventType::PREEMPTED), 3u); // T1, T3, T5
    EXPECT_EQ(result.cpuBusyTime(), 12);
    EXPECT_EQ(result.completionTime(1), 4);
    EXPECT_EQ(result.completionTime(3), 6);
    EXPECT_EQ(result.completionTime(5), 6);
    EXPECT_TRUE(result.allCompleted());
}

// ---------------------------------------------------------------------------
// Determinism
// ---------------------------------------------------------------------------

TEST(Phase15IntegrationTest, DeterministicRepeatedExecution) {
    Workload workload;
    for (int id : {0, 4, 8}) {
        Task task(id, 0, 5, 60, 60, 10);
        task.addPhase(PhaseType::CPU, 10);
        workload.addTask(std::move(task));
    }

    const ExecutionResult result1 = runPhase15(workload, 4);
    const ExecutionResult result2 = runPhase15(workload, 4);

    EXPECT_TRUE(tracesEqual(result1, result2));
    EXPECT_EQ(result1.totalTime(), result2.totalTime());
    EXPECT_EQ(result1.cpuBusyTime(), result2.cpuBusyTime());
    EXPECT_EQ(result1.cpuIdleTime(), result2.cpuIdleTime());
    EXPECT_EQ(result1.totalMigrations(), result2.totalMigrations());
    EXPECT_EQ(result1.totalSteals(), result2.totalSteals());
    EXPECT_EQ(result1.migrationsPerCore(), result2.migrationsPerCore());
    EXPECT_EQ(result1.stealsPerCore(), result2.stealsPerCore());
    EXPECT_EQ(result1.balancingDecisions(), result2.balancingDecisions());

    for (int id : {0, 4, 8}) {
        EXPECT_EQ(result1.completionTime(id), result2.completionTime(id));
    }
}

TEST(Phase15IntegrationTest, DeterministicPreemptiveStealRun) {
    Workload workload;
    for (int id : {1, 3, 5}) {
        Task task(id, 0, 5, 20, 10, 4);
        task.addPhase(PhaseType::CPU, 4);
        workload.addTask(std::move(task));
    }

    const auto run = [&]() {
        return runPhase15With(workload, 2,
                              std::make_unique<RoundRobinScheduler>(2));
    };

    const ExecutionResult result1 = run();
    const ExecutionResult result2 = run();
    EXPECT_TRUE(tracesEqual(result1, result2));
}

// ---------------------------------------------------------------------------
// Metrics consistency
// ---------------------------------------------------------------------------

TEST(Phase15IntegrationTest, MetricsConsistencyInvariants) {
    Workload workload;
    for (int id : {0, 4, 8, 16, 20}) {
        Task task(id, 0, 5, 60, 60, 10);
        task.addPhase(PhaseType::CPU, 10);
        workload.addTask(std::move(task));
    }

    const ExecutionResult result = runPhase15(workload, 4);

    int busySum = 0;
    int idleSum = 0;
    for (const auto& m : result.perCoreMetrics()) {
        busySum += m.busyTime;
        idleSum += m.idleTime;
        EXPECT_GE(m.utilization, 0.0);
        EXPECT_LE(m.utilization, 1.0);
    }
    EXPECT_EQ(busySum, result.cpuBusyTime());
    EXPECT_EQ(idleSum, result.cpuIdleTime());
    EXPECT_EQ(result.cpuBusyTime(), static_cast<int>(totalCpuRequirement(workload)));

    const double expected =
        static_cast<double>(result.cpuBusyTime()) /
        (static_cast<double>(result.totalTime()) * 4.0);
    EXPECT_NEAR(result.overallCapacityUtilization(), expected, 1e-9);

    int migSum = 0;
    int stealSum = 0;
    for (std::size_t i = 0; i < result.coreCount(); ++i) {
        migSum += result.migrationsPerCore()[i];
        stealSum += result.stealsPerCore()[i];
    }
    EXPECT_EQ(migSum, result.totalMigrations());
    EXPECT_EQ(stealSum, result.totalSteals());
}

TEST(Phase15IntegrationTest, BalancingDecisionsMatchExecutedMoves) {
    Workload workload;
    for (int id : {0, 4, 8}) {
        Task task(id, 0, 5, 60, 60, 10);
        task.addPhase(PhaseType::CPU, 10);
        workload.addTask(std::move(task));
    }

    const ExecutionResult result = runPhase15(workload, 4);

    // One explainable decision per executed migration/steal.
    EXPECT_EQ(result.balancingDecisions().size(),
              static_cast<std::size_t>(result.totalMigrations() +
                                       result.totalSteals()));
    for (const auto& decision : result.balancingDecisions()) {
        EXPECT_FALSE(decision.empty());
    }
}

// ---------------------------------------------------------------------------
// Conservation vs the Phase 14 baseline
// ---------------------------------------------------------------------------

TEST(Phase15IntegrationTest, TotalsConservedAgainstBaseline) {
    Workload workload = createCpuIoWorkload(8, 3, 2);
    const ExecutionResult baseline = runBaseline(workload, 4);
    const ExecutionResult balanced = runPhase15(workload, 4);

    // Adaptive balancing must never create or destroy CPU work.
    EXPECT_EQ(balanced.cpuBusyTime(), baseline.cpuBusyTime());
    EXPECT_EQ(balanced.cpuIdleTime(), baseline.cpuIdleTime());
    EXPECT_EQ(balanced.totalTime(), baseline.totalTime());
    EXPECT_EQ(balanced.allCompleted(), baseline.allCompleted());
}

// ---------------------------------------------------------------------------
// Edge cases and input validation
// ---------------------------------------------------------------------------

TEST(Phase15IntegrationTest, EmptyWorkloadNoExecution) {
    Workload workload;
    auto execScheduler = std::make_unique<HybridScheduler>(workload, 2);
    EXPECT_FALSE(execScheduler->isValid());

    ExecutionEngine engine(workload, std::move(execScheduler), 2, true);
    const ExecutionResult result = engine.run();

    EXPECT_EQ(result.cpuBusyTime(), 0);
    EXPECT_EQ(result.totalMigrations(), 0);
    EXPECT_EQ(result.totalSteals(), 0);
    EXPECT_TRUE(result.balancingDecisions().empty());
}

TEST(Phase15IntegrationTest, ZeroCoreCountRejected) {
    Workload workload = createCpuOnlyWorkload(3, 3);
    auto execScheduler = std::make_unique<HybridScheduler>(workload, 4);
    EXPECT_THROW(
        { ExecutionEngine engine(workload, std::move(execScheduler), 0, true); },
        std::invalid_argument);
}

TEST(Phase15IntegrationTest, InvalidBalancingThresholdRejected) {
    Workload workload = createCpuOnlyWorkload(3, 3);
    auto execScheduler = std::make_unique<HybridScheduler>(workload, 2);
    EXPECT_THROW(
        { ExecutionEngine engine(workload, std::move(execScheduler), 2, true, 0.0); },
        std::invalid_argument);
    EXPECT_THROW(
        { ExecutionEngine engine(workload, std::make_unique<HybridScheduler>(workload, 2),
                                 2, true, 1.0); },
        std::invalid_argument);
}

TEST(Phase15IntegrationTest, OverloadedSingleCoreMayMissDeadlines) {
    // Overloaded single core: missed deadlines are legitimate and must be
    // reported from the real execution; conservation still holds.
    Workload workload = createCpuOnlyWorkload(5, 5);
    const ExecutionResult result = runPhase15(workload, 1);

    EXPECT_EQ(result.cpuBusyTime(), 25);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalMigrations(), 0);
    EXPECT_EQ(result.totalSteals(), 0);

    const DeadlineAnalyzer analyzer;
    const OverallDeadlineResult deadlines = analyzer.analyze(workload, result);
    EXPECT_GE(deadlines.missedCount, 1);
}

TEST(Phase15IntegrationTest, CapacityAdequateMultiCoreMeetsDeadlines) {
    Workload workload = createCpuIoWorkload(4, 2, 1);
    const ExecutionResult result = runPhase15(workload, 4);

    const DeadlineAnalyzer analyzer;
    const OverallDeadlineResult deadlines = analyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0);
}
