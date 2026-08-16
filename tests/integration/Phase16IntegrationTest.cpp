#include <gtest/gtest.h>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "src/scheduler/EDFScheduler.h"
#include "src/scheduler/HybridScheduler.h"
#include "src/scheduler/MultiCoreMetrics.h"
#include "src/scheduler/RoundRobinScheduler.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/core/Task.h"
#include "src/workload/Workload.h"
#include "src/realtime/RealtimeTypes.h"
#include "src/realtime/DeadlineAnalyzer.h"

using namespace ahs;

namespace {

// Run the Phase 16 path: EDFScheduler (G-EDF) + global scheduling layer.
ExecutionResult runPhase16(const Workload& workload, std::size_t coreCount) {
    auto execScheduler = std::make_unique<EDFScheduler>();
    ExecutionEngine engine(workload, std::move(execScheduler), coreCount,
                           /* enableAdaptiveBalancing = */ false,
                           /* imbalanceThreshold = */ 0.25,
                           /* enableGlobalScheduling = */ true);
    return engine.run();
}

// Run global scheduling with a specific scheduler (preemptive policies).
ExecutionResult runPhase16With(const Workload& workload,
                               std::size_t coreCount,
                               std::unique_ptr<Scheduler> scheduler) {
    ExecutionEngine engine(workload, std::move(scheduler), coreCount,
                           /* enableAdaptiveBalancing = */ false,
                           /* imbalanceThreshold = */ 0.25,
                           /* enableGlobalScheduling = */ true);
    return engine.run();
}

// Phase 15 engine (partitioned queues + adaptive balancing) for comparison.
ExecutionResult runPhase15(const Workload& workload, std::size_t coreCount) {
    auto execScheduler = std::make_unique<HybridScheduler>(workload, coreCount);
    ExecutionEngine engine(workload, std::move(execScheduler), coreCount,
                           /* enableAdaptiveBalancing = */ true);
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

// Total CPU time a task must execute (sum of its CPU phase durations).
long long cpuTimeOf(const Task& task) {
    long long total = 0;
    for (const auto& phase : task.getPhases()) {
        if (phase.type == PhaseType::CPU) {
            total += phase.duration;
        }
    }
    return total;
}

// Count, per task, how much CPU time the trace actually executed it
// (PREEMPTED + CPU_COMPLETED deltas between CPU_STARTED events).
// Returns false if a task ever runs on two cores simultaneously.
bool executedCpuTimes(const ExecutionResult& result, std::map<int, long long>& out,
                      bool& overlapFree) {
    out.clear();
    overlapFree = true;
    // taskId -> core currently running on (-1 = not running)
    std::map<int, int> runningOn;
    std::map<int, int> runningSince;
    for (const auto& event : result.trace()) {
        if (!event.taskId.has_value()) {
            continue;
        }
        const int id = *event.taskId;
        switch (event.type) {
            case EventType::CPU_STARTED: {
                const int core = event.coreId.has_value() ? *event.coreId : -1;
                if (runningOn.count(id) != 0 && runningOn[id] != -1) {
                    overlapFree = false; // already running elsewhere
                }
                runningOn[id] = core;
                runningSince[id] = event.startTime;
                break;
            }
            case EventType::CPU_COMPLETED:
            case EventType::PREEMPTED:
            case EventType::IO_STARTED: {
                const int core = event.coreId.has_value() ? *event.coreId : -1;
                if (runningOn.count(id) == 0 || runningOn[id] == -1) {
                    // Nothing running (e.g. consecutive I/O phases emit
                    // IO_STARTED without a preceding CPU run): nothing to
                    // close, and never an overlap.
                    break;
                }
                if (runningOn[id] != core) {
                    overlapFree = false;
                }
                out[id] += event.endTime - runningSince[id];
                runningOn[id] = -1;
                break;
            }
            default:
                break;
        }
    }
    return true;
}

// All CPU_STARTED (start time, core) of a task, in trace order.
std::vector<std::pair<int, int>> cpuStartsOf(const ExecutionResult& result,
                                             int taskId) {
    std::vector<std::pair<int, int>> starts;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED &&
            event.taskId.has_value() && *event.taskId == taskId &&
            event.coreId.has_value()) {
            starts.emplace_back(event.startTime, *event.coreId);
        }
    }
    return starts;
}

Task makeCpuTask(int id, int arrival, int duration,
                 int deadline = 30, int period = 30) {
    Task task(id, arrival, 1, deadline, period, duration);
    task.addPhase(PhaseType::CPU, duration);
    return task;
}

Workload cpuOnlyWorkload(std::vector<std::tuple<int, int, int, int>> spec) {
    // (id, arrival, cpu duration, deadline)
    Workload workload;
    for (const auto& [id, arrival, duration, deadline] : spec) {
        workload.addTask(makeCpuTask(id, arrival, duration, deadline, deadline));
    }
    return workload;
}

} // namespace

// ---------------------------------------------------------------------------
// Single core
// ---------------------------------------------------------------------------

TEST(Phase16IntegrationTest, SingleCoreConservationAndNoMigration) {
    Workload workload = cpuOnlyWorkload(
        {{0, 0, 3, 20}, {1, 0, 3, 20}, {2, 0, 3, 20}});
    const ExecutionResult result = runPhase16(workload, 1);

    EXPECT_EQ(result.coreCount(), 1u);
    EXPECT_EQ(result.cpuBusyTime(), 9);
    EXPECT_EQ(result.totalTime(), 9);
    EXPECT_EQ(countEvents(result, EventType::TASK_MIGRATED), 0u);
    EXPECT_EQ(countEvents(result, EventType::TASK_STOLEN), 0u);
    EXPECT_EQ(result.totalMigrations(), 0);
    EXPECT_EQ(result.totalSteals(), 0);
    EXPECT_TRUE(result.allCompleted());

    // Deterministic G-EDF order (all deadlines equal -> arrival, then ID).
    const auto starts0 = cpuStartsOf(result, 0);
    const auto starts1 = cpuStartsOf(result, 1);
    const auto starts2 = cpuStartsOf(result, 2);
    ASSERT_EQ(starts0.size(), 1u);
    ASSERT_EQ(starts1.size(), 1u);
    ASSERT_EQ(starts2.size(), 1u);
    EXPECT_EQ(starts0[0].first, 0);
    EXPECT_EQ(starts1[0].first, 3);
    EXPECT_EQ(starts2[0].first, 6);
    EXPECT_EQ(result.completionTime(0), 3);
    EXPECT_EQ(result.completionTime(1), 6);
    EXPECT_EQ(result.completionTime(2), 9);

    // Global queue stats: 3 arrivals at t=0, so max 3 / 3 enqueues.
    EXPECT_EQ(result.globalQueueMaxLength(), 3);
    EXPECT_EQ(result.globalQueueTotalEnqueues(), 3);
}

TEST(Phase16IntegrationTest, SingleCoreGEDFSelectsEarliestAbsoluteDeadline) {
    // Same arrival, different relative deadlines -> absolute deadlines drive
    // the order: T2 (0+10=10), T1 (0+20=20), T3 (0+30=30).
    Workload workload = cpuOnlyWorkload(
        {{1, 0, 5, 20}, {2, 0, 5, 10}, {3, 0, 5, 30}});
    const ExecutionResult result = runPhase16(workload, 1);

    EXPECT_EQ(result.cpuBusyTime(), 15);
    EXPECT_EQ(result.totalTime(), 15);
    EXPECT_EQ(result.completionTime(2), 5);
    EXPECT_EQ(result.completionTime(1), 10);
    EXPECT_EQ(result.completionTime(3), 15);
    EXPECT_EQ(cpuStartsOf(result, 2)[0].first, 0);
    EXPECT_EQ(cpuStartsOf(result, 1)[0].first, 5);
    EXPECT_EQ(cpuStartsOf(result, 3)[0].first, 10);
}

TEST(Phase16IntegrationTest, EqualDeadlineTieBreakIsDeterministic) {
    Workload workload = cpuOnlyWorkload(
        {{1, 0, 5, 10}, {2, 0, 5, 10}});
    const ExecutionResult first = runPhase16(workload, 1);
    const ExecutionResult second = runPhase16(workload, 1);

    EXPECT_TRUE(tracesEqual(first, second));
    EXPECT_EQ(first.completionTime(1), 5);
    EXPECT_EQ(first.completionTime(2), 10);
    EXPECT_EQ(first.globalDecisions().size(), 2u);
    EXPECT_EQ(first.globalDecisions(), second.globalDecisions());
}

TEST(Phase16IntegrationTest, StaggeredArrivalsJoinGlobalQueueInOrder) {
    Workload workload = cpuOnlyWorkload(
        {{1, 0, 5, 10}, {2, 3, 5, 10}});
    const ExecutionResult result = runPhase16(workload, 1);

    EXPECT_EQ(result.cpuBusyTime(), 10);
    EXPECT_EQ(result.totalTime(), 10);
    EXPECT_EQ(result.completionTime(1), 5);
    EXPECT_EQ(result.completionTime(2), 10);
    EXPECT_EQ(cpuStartsOf(result, 2)[0].first, 5);
    // The late arrival was enqueued after T1 started; max queue length 1.
    EXPECT_EQ(result.globalQueueTotalEnqueues(), 2);
}

// ---------------------------------------------------------------------------
// Multi-core: simultaneous execution
// ---------------------------------------------------------------------------

TEST(Phase16IntegrationTest, TwoCoresRunDifferentTasksConcurrently) {
    Workload workload = cpuOnlyWorkload(
        {{1, 0, 5, 20}, {2, 0, 5, 20}, {3, 0, 5, 20}, {4, 0, 5, 20}});
    const ExecutionResult result = runPhase16(workload, 2);

    EXPECT_EQ(result.coreCount(), 2u);
    EXPECT_EQ(result.cpuBusyTime(), 20);
    EXPECT_EQ(result.totalTime(), 10);
    EXPECT_TRUE(result.allCompleted());
    for (int id : {1, 2}) {
        EXPECT_EQ(result.completionTime(id), 5);
        EXPECT_EQ(cpuStartsOf(result, id).size(), 1u);
    }
    for (int id : {3, 4}) {
        EXPECT_EQ(result.completionTime(id), 10);
        EXPECT_EQ(cpuStartsOf(result, id).size(), 1u);
    }

    // Global G-EDF: both cores run different tasks at t=0.
    EXPECT_EQ(cpuStartsOf(result, 1)[0], std::make_pair(0, 0));
    EXPECT_EQ(cpuStartsOf(result, 2)[0], std::make_pair(0, 1));
    EXPECT_EQ(cpuStartsOf(result, 3)[0], std::make_pair(5, 0));
    EXPECT_EQ(cpuStartsOf(result, 4)[0], std::make_pair(5, 1));

    EXPECT_EQ(result.totalMigrations(), 0);
    EXPECT_EQ(result.globalQueueMaxLength(), 4);
    EXPECT_EQ(result.globalQueueTotalEnqueues(), 4);
    EXPECT_EQ(result.globalDecisions().size(), 4u);
}

TEST(Phase16IntegrationTest, MoreCoresThanTasksLeavesCoresIdle) {
    Workload workload = cpuOnlyWorkload(
        {{0, 0, 4, 10}, {1, 0, 4, 10}});
    const ExecutionResult result = runPhase16(workload, 8);

    EXPECT_EQ(result.cpuBusyTime(), 8);
    EXPECT_EQ(result.totalTime(), 4);
    EXPECT_EQ(result.cpuIdleTime(), 24); // 8 cores * 4 - 8
    EXPECT_EQ(result.completionTime(0), 4);
    EXPECT_EQ(result.completionTime(1), 4);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_DOUBLE_EQ(result.overallCapacityUtilization(), 8.0 / (4.0 * 8.0));

    const auto& metrics = result.perCoreMetrics();
    ASSERT_EQ(metrics.size(), 8u);
    EXPECT_EQ(metrics[0].busyTime, 4);
    EXPECT_EQ(metrics[1].busyTime, 4);
    for (std::size_t i = 2; i < metrics.size(); ++i) {
        EXPECT_EQ(metrics[i].busyTime, 0);
        EXPECT_EQ(metrics[i].idleTime, 4);
    }
}

TEST(Phase16IntegrationTest, NoDupExecutionNoLostTasksMixedWorkload) {
    // Mix of CPU-only and CPU/IO tasks on two cores. The general invariant:
    // every task executes exactly its CPU budget, on at most one core at a
    // time, and completes exactly once.
    Workload workload;
    {
        Task t(1, 0, 1, 30, 30, 8);
        t.addPhase(PhaseType::CPU, 4); t.addPhase(PhaseType::IO, 4);
        t.addPhase(PhaseType::CPU, 4);
        workload.addTask(std::move(t));
    }
    {
        Task t(2, 1, 1, 30, 30, 6);
        t.addPhase(PhaseType::CPU, 6);
        workload.addTask(std::move(t));
    }
    {
        Task t(3, 2, 1, 30, 30, 8);
        t.addPhase(PhaseType::CPU, 4); t.addPhase(PhaseType::IO, 2);
        t.addPhase(PhaseType::CPU, 4);
        workload.addTask(std::move(t));
    }
    {
        Task t(4, 3, 1, 30, 30, 10);
        t.addPhase(PhaseType::CPU, 10);
        workload.addTask(std::move(t));
    }

    const ExecutionResult result = runPhase16(workload, 2);

    long long expectedCpu = 0;
    std::map<int, long long> expectedPerTask;
    for (std::size_t i = 0; i < workload.taskCount(); ++i) {
        expectedCpu += cpuTimeOf(workload[i]);
        expectedPerTask[workload[i].getId()] = cpuTimeOf(workload[i]);
    }

    std::map<int, long long> executed;
    bool overlapFree = false;
    executedCpuTimes(result, executed, overlapFree);
    EXPECT_TRUE(overlapFree);
    ASSERT_EQ(executed.size(), workload.taskCount());
    for (const auto& [id, time] : executed) {
        EXPECT_EQ(time, expectedPerTask[id])
            << "task " << id << " must execute its exact CPU budget";
    }

    EXPECT_EQ(result.cpuBusyTime(), static_cast<int>(expectedCpu));
    EXPECT_EQ(result.cpuBusyTime() + result.cpuIdleTime(),
              static_cast<int>(result.totalTime() * result.coreCount()));
    EXPECT_TRUE(result.allCompleted());
}

// ---------------------------------------------------------------------------
// I/O -> global READY -> resume on another core (real migration)
// ---------------------------------------------------------------------------

TEST(Phase16IntegrationTest, IoCompletionReturnsTaskToGlobalQueueAndMigrates) {
    // T0: CPU6 d20, T2: CPU10 d10, T1: CPU4 IO4 CPU4 d20. Two cores.
    //
    // t=0  c0<-T2 (abs 10), c1<-T0 (abs 20; T1 id tie-loses)
    // t=6  T0 done on c1; c1<-T1; T1 runs c1 6-10, then IO 10-14
    // t=10 T2 done on c0
    // t=14 T1 READY again -> global queue; c0 free -> T1 RESumes on c0 ->
    //       real migration Core 1 -> Core 0
    Workload workload = cpuOnlyWorkload(
        {{0, 0, 6, 20}, {2, 0, 10, 10}});
    {
        Task t1(1, 0, 1, 20, 20, 12);
        t1.addPhase(PhaseType::CPU, 4);
        t1.addPhase(PhaseType::IO, 4);
        t1.addPhase(PhaseType::CPU, 4);
        workload.addTask(std::move(t1));
    }

    const ExecutionResult result = runPhase16(workload, 2);

    EXPECT_EQ(result.totalTime(), 18);
    EXPECT_EQ(result.cpuBusyTime(), 24); // 6 + 10 + 4 + 4
    EXPECT_EQ(result.completionTime(0), 6);
    EXPECT_EQ(result.completionTime(2), 10);
    EXPECT_EQ(result.completionTime(1), 18);
    EXPECT_TRUE(result.allCompleted());

    // T1 executes on two DIFFERENT cores: c1 (6-10) then c0 (14-18).
    const auto t1Starts = cpuStartsOf(result, 1);
    ASSERT_EQ(t1Starts.size(), 2u);
    EXPECT_EQ(t1Starts[0], std::make_pair(6, 1));
    EXPECT_EQ(t1Starts[1], std::make_pair(14, 0));

    // Exactly one real migration, Core 1 -> Core 0, recorded everywhere.
    EXPECT_EQ(result.totalMigrations(), 1);
    EXPECT_EQ(countEvents(result, EventType::TASK_MIGRATED), 1u);
    EXPECT_EQ(result.migrationsPerCore()[0], 1);
    EXPECT_EQ(result.migrationsPerCore()[1], 0);

    int migSrc = -1, migDst = -1;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::TASK_MIGRATED) {
            ASSERT_TRUE(event.coreId.has_value());
            ASSERT_TRUE(event.targetCoreId.has_value());
            migSrc = *event.coreId;
            migDst = *event.targetCoreId;
            EXPECT_EQ(*event.taskId, 1);
        }
    }
    EXPECT_EQ(migSrc, 1);
    EXPECT_EQ(migDst, 0);

    // Per-core accounting: c0 busy 14 (T2 0-10 + T1 14-18), c1 busy 10.
    const auto& metrics = result.perCoreMetrics();
    EXPECT_EQ(metrics[0].busyTime, 14);
    EXPECT_EQ(metrics[1].busyTime, 10);
    EXPECT_EQ(metrics[0].busyTime + metrics[1].busyTime, result.cpuBusyTime());

    // Queue statistics: 3 enqueues at t=0, 1 at t=14; max length 3.
    EXPECT_EQ(result.globalQueueMaxLength(), 3);
    EXPECT_EQ(result.globalQueueTotalEnqueues(), 4);

    // Decision log: 4 dispatches + 1 migration = 5 lines, chronological,
    // ending with the G-EDF resume decision.
    const auto& decisions = result.globalDecisions();
    ASSERT_EQ(decisions.size(), 5u);
    bool foundMigrationLine = false;
    std::string lastLine;
    for (const auto& line : decisions) {
        if (line.find("migrated Core 1 -> Core 0") != std::string::npos) {
            foundMigrationLine = true;
        }
        lastLine = line;
    }
    EXPECT_TRUE(foundMigrationLine);
    EXPECT_NE(lastLine.find("Core 0 -> T1 (G-EDF: absolute deadline 20"),
              std::string::npos);
}

// ---------------------------------------------------------------------------
// Preemption / requeue (quantum-based, per simulator semantics)
// ---------------------------------------------------------------------------

TEST(Phase16IntegrationTest, RrPreemptionRequeuesGloballyAndMigrates) {
    // T0 CPU6 d100, T1 CPU4 d30, T2 CPU4 d10, all arrival 0, 2 cores,
    // Round-Robin quantum 2.
    //
    // t=0  c0<-T0, c1<-T1 (RR FIFO order T0, T1)
    // t=2  T0, T1 preempted (2 units each); global queue {T0,T1,T2}
    //      c0<-T2 (RR FIFO), c1<-T0 -> MIGRATION T0 Core 0 -> Core 1
    // t=4  T2, T0 preempted; global queue {T0,T1,T2}
    //      c0<-T1 -> MIGRATION T1 Core 1 -> Core 0; c1<-T0
    // t=6  T0 (c1) and T1 (c0) complete (remaining 2 <= quantum);
    //      c0<-T2
    // t=8  T2 completes.
    //
    // Total migrations 2; busy 14 = 6+4+4; remaining time always preserved.
    Workload workload = cpuOnlyWorkload(
        {{0, 0, 6, 100}, {1, 0, 4, 30}, {2, 0, 4, 10}});

    auto rr = std::make_unique<RoundRobinScheduler>(2);
    const ExecutionResult result = runPhase16With(workload, 2, std::move(rr));

    EXPECT_EQ(result.totalTime(), 8);
    EXPECT_EQ(result.cpuBusyTime(), 14);
    EXPECT_EQ(result.completionTime(0), 6);
    EXPECT_EQ(result.completionTime(1), 6);
    EXPECT_EQ(result.completionTime(2), 8);
    EXPECT_TRUE(result.allCompleted());

    // Preemption happened 4 times: T0@2 (c0), T1@2 (c1), T2@4 (c0), T0@4 (c1).
    EXPECT_EQ(countEvents(result, EventType::PREEMPTED), 4u);

    // Two real cross-core migrations, one into each core, with matching
    // events, counters, and decision lines.
    EXPECT_EQ(result.totalMigrations(), 2);
    EXPECT_EQ(countEvents(result, EventType::TASK_MIGRATED), 2u);
    EXPECT_EQ(result.migrationsPerCore()[0], 1);
    EXPECT_EQ(result.migrationsPerCore()[1], 1);

    int migrationCount = 0;
    for (const auto& event : result.trace()) {
        if (event.type != EventType::TASK_MIGRATED) {
            continue;
        }
        migrationCount++;
        ASSERT_TRUE(event.taskId.has_value());
        ASSERT_TRUE(event.coreId.has_value());
        ASSERT_TRUE(event.targetCoreId.has_value());
        if (migrationCount == 1) {
            EXPECT_EQ(*event.taskId, 0);
            EXPECT_EQ(*event.coreId, 0);
            EXPECT_EQ(*event.targetCoreId, 1);
            EXPECT_EQ(event.startTime, 2);
        } else {
            EXPECT_EQ(*event.taskId, 1);
            EXPECT_EQ(*event.coreId, 1);
            EXPECT_EQ(*event.targetCoreId, 0);
            EXPECT_EQ(event.startTime, 4);
        }
    }

    // Every task executed its exact CPU budget (no loss, no duplication).
    std::map<int, long long> executed;
    bool overlapFree = false;
    executedCpuTimes(result, executed, overlapFree);
    EXPECT_TRUE(overlapFree);
    ASSERT_EQ(executed.size(), 3u);
    EXPECT_EQ(executed[0], 6);
    EXPECT_EQ(executed[1], 4);
    EXPECT_EQ(executed[2], 4);

    // Migration decision lines mirror the trace events.
    const auto& decisions = result.globalDecisions();
    int migLines = 0;
    for (const auto& line : decisions) {
        if (line.find("migrated Core") != std::string::npos) {
            migLines++;
        }
    }
    EXPECT_EQ(migLines, 2);

    // Queue statistics: 3 arrivals + 4 preemption requeues = 7 enqueues;
    // the queue never exceeds 3 READY tasks.
    EXPECT_EQ(result.globalQueueMaxLength(), 3);
    EXPECT_EQ(result.globalQueueTotalEnqueues(), 7);
}

// ---------------------------------------------------------------------------
// Deadlines
// ---------------------------------------------------------------------------

TEST(Phase16IntegrationTest, FeasibleWorkloadMeetsAllDeadlines) {
    Workload workload = cpuOnlyWorkload(
        {{1, 0, 2, 5}, {2, 0, 2, 5}});
    const ExecutionResult result = runPhase16(workload, 1);

    const DeadlineAnalyzer analyzer;
    const auto deadlines = analyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0);
    EXPECT_TRUE(result.allCompleted());
}

TEST(Phase16IntegrationTest, OverloadedWorkloadMissesDeadlines) {
    // 1 core, 12 units of CPU with absolute deadlines at 5: G-EDF cannot
    // meet them; the analyzer must report genuine MISSED results.
    Workload workload = cpuOnlyWorkload(
        {{1, 0, 6, 5}, {2, 0, 6, 5}});
    const ExecutionResult result = runPhase16(workload, 1);

    EXPECT_TRUE(result.allCompleted()); // both do complete, just late
    EXPECT_EQ(result.completionTime(1), 6);
    EXPECT_EQ(result.completionTime(2), 12);

    const DeadlineAnalyzer analyzer;
    const auto deadlines = analyzer.analyze(workload, result);
    EXPECT_FALSE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 2);
    for (const auto& tr : deadlines.taskResults) {
        EXPECT_FALSE(tr.metDeadline);
    }
}

// ---------------------------------------------------------------------------
// Global queue statistics / meters internally consistent
// ---------------------------------------------------------------------------

TEST(Phase16IntegrationTest, MetricsAreMathematicallyConsistent) {
    Workload workload = cpuOnlyWorkload(
        {{0, 0, 6, 20}, {2, 0, 10, 10}});
    {
        Task t1(1, 0, 1, 20, 20, 12);
        t1.addPhase(PhaseType::CPU, 4);
        t1.addPhase(PhaseType::IO, 4);
        t1.addPhase(PhaseType::CPU, 4);
        workload.addTask(std::move(t1));
    }

    const ExecutionResult result = runPhase16(workload, 2);

    // Per-core busy sums equal the global busy counter.
    const auto& metrics = result.perCoreMetrics();
    int busySum = 0;
    int idleSum = 0;
    for (const auto& m : metrics) {
        busySum += m.busyTime;
        idleSum += m.idleTime;
    }
    EXPECT_EQ(busySum, result.cpuBusyTime());
    EXPECT_EQ(idleSum, result.cpuIdleTime());
    EXPECT_EQ(busySum + idleSum,
              static_cast<int>(result.totalTime() * result.coreCount()));

    // Capacity utilization matches its definition.
    EXPECT_DOUBLE_EQ(result.overallCapacityUtilization(),
                     static_cast<double>(result.cpuBusyTime()) /
                         (static_cast<double>(result.totalTime()) *
                          static_cast<double>(result.coreCount())));

    // Migrations: counters == trace events == decision lines.
    int migCounterSum = 0;
    for (int m : result.migrationsPerCore()) {
        migCounterSum += m;
    }
    EXPECT_EQ(migCounterSum, result.totalMigrations());
    EXPECT_EQ(static_cast<int>(countEvents(result, EventType::TASK_MIGRATED)),
              result.totalMigrations());
    int migLines = 0;
    for (const auto& line : result.globalDecisions()) {
        if (line.find("migrated Core") != std::string::npos) {
            migLines++;
        }
    }
    EXPECT_EQ(migLines, result.totalMigrations());

    // Deadline analysis agrees with the completion times.
    const DeadlineAnalyzer analyzer;
    const auto deadlines = analyzer.analyze(workload, result);
    EXPECT_EQ(deadlines.missedCount, 0);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
}

// ---------------------------------------------------------------------------
// Comparison with Phase 15 (partitioned + stealing)
// ---------------------------------------------------------------------------

TEST(Phase16IntegrationTest, GlobalSchedulingConservesLikePartitioned) {
    // The classic Phase 15 imbalanced fixture: ids 0,4,8 all land on core 0.
    // Both engines must execute all 30 CPU units; G-EDF finishes T0 on c0,
    // T4 on c1, T8 on c2 (tie-break by ID), conserving exactly as much
    // execution as the partitioned+stealing engine.
    Workload workload = cpuOnlyWorkload(
        {{0, 0, 10, 60}, {4, 0, 10, 60}, {8, 0, 10, 60}});

    const ExecutionResult global = runPhase16(workload, 4);
    const ExecutionResult partitioned = runPhase15(workload, 4);

    EXPECT_EQ(global.cpuBusyTime(), partitioned.cpuBusyTime());
    EXPECT_EQ(global.cpuBusyTime(), 30);
    EXPECT_TRUE(global.allCompleted());
    EXPECT_TRUE(partitioned.allCompleted());
    for (int id : {0, 4, 8}) {
        EXPECT_EQ(global.completionTime(id), 10);
        EXPECT_EQ(partitioned.completionTime(id), 10);
    }
    // Global mode never steals; any core change is a migration.
    EXPECT_EQ(global.totalSteals(), 0);
    EXPECT_EQ(global.totalMigrations(), 0);
}

// ---------------------------------------------------------------------------
// Edge cases and invalid input
// ---------------------------------------------------------------------------

TEST(Phase16IntegrationTest, EmptyWorkloadProducesEmptyResult) {
    Workload workload;
    const ExecutionResult result = runPhase16(workload, 2);

    EXPECT_EQ(result.totalTime(), 0);
    EXPECT_EQ(result.cpuBusyTime(), 0);
    EXPECT_EQ(result.cpuIdleTime(), 0);
    EXPECT_EQ(result.trace().size(), 0u);
    EXPECT_TRUE(result.globalDecisions().empty());
    EXPECT_EQ(result.globalQueueMaxLength(), 0);
    EXPECT_EQ(result.globalQueueTotalEnqueues(), 0);
    EXPECT_TRUE(result.allCompleted());
}

TEST(Phase16IntegrationTest, ZeroCoresRejected) {
    Workload workload = cpuOnlyWorkload({{0, 0, 3, 10}});
    auto scheduler = std::make_unique<EDFScheduler>();
    EXPECT_THROW(
        ExecutionEngine engine(workload, std::move(scheduler), 0, false, 0.25, true),
        std::invalid_argument);
}

TEST(Phase16IntegrationTest, AdaptiveAndGlobalModesAreMutuallyExclusive) {
    Workload workload = cpuOnlyWorkload({{0, 0, 3, 10}});
    auto scheduler = std::make_unique<EDFScheduler>();
    EXPECT_THROW(
        ExecutionEngine engine(workload, std::move(scheduler), 2, true, 0.25, true),
        std::invalid_argument);
}

TEST(Phase16IntegrationTest, GlobalModeDeterministicAcrossRuns) {
    Workload workload = cpuOnlyWorkload(
        {{0, 0, 6, 20}, {2, 0, 10, 10}});
    {
        Task t1(1, 0, 1, 20, 20, 12);
        t1.addPhase(PhaseType::CPU, 4);
        t1.addPhase(PhaseType::IO, 4);
        t1.addPhase(PhaseType::CPU, 4);
        workload.addTask(std::move(t1));
    }

    const ExecutionResult first = runPhase16(workload, 2);
    const ExecutionResult second = runPhase16(workload, 2);

    EXPECT_TRUE(tracesEqual(first, second));
    EXPECT_EQ(first.globalDecisions(), second.globalDecisions());
    EXPECT_EQ(first.globalQueueMaxLength(), second.globalQueueMaxLength());
    EXPECT_EQ(first.globalQueueTotalEnqueues(),
              second.globalQueueTotalEnqueues());
    EXPECT_EQ(first.totalMigrations(), second.totalMigrations());
}

TEST(Phase16IntegrationTest, GlobalSchedulingGatedForSingleCoreToo) {
    // Phase 16 global semantics apply with one core as well: the decision
    // log and queue stats are produced, and a single-core global run is
    // numerically identical to the classic single-core execution.
    Workload workload = cpuOnlyWorkload(
        {{1, 0, 5, 20}, {2, 5, 5, 15}});
    const ExecutionResult result = runPhase16(workload, 1);

    EXPECT_EQ(result.totalTime(), 10);
    EXPECT_EQ(result.cpuBusyTime(), 10);
    EXPECT_FALSE(result.globalDecisions().empty());
    EXPECT_EQ(result.completionTime(1), 5);
    EXPECT_EQ(result.completionTime(2), 10);
}