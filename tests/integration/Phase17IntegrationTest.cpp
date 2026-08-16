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
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/core/Task.h"
#include "src/workload/Workload.h"
#include "src/realtime/RealtimeTypes.h"
#include "src/realtime/DeadlineAnalyzer.h"
#include "src/realtime/GlobalSchedulabilityAnalyzer.h"

using namespace ahs;

namespace {

// Phase 17 closes the loop between the G-EDF schedulability analysis and the
// actual Phase 16 global execution engine. These helpers drive both sides.

AnalysisResult analyzeGlobal(const Workload& workload, std::size_t coreCount) {
    return GlobalSchedulabilityAnalyzer().analyze(workload, coreCount);
}

// Run the Phase 16 path: EDFScheduler (G-EDF) + global scheduling layer.
ExecutionResult runPhase16(const Workload& workload, std::size_t coreCount) {
    auto execScheduler = std::make_unique<EDFScheduler>();
    ExecutionEngine engine(workload, std::move(execScheduler), coreCount,
                           /* enableAdaptiveBalancing = */ false,
                           /* imbalanceThreshold = */ 0.25,
                           /* enableGlobalScheduling = */ true);
    return engine.run();
}

OverallDeadlineResult deadlineSummary(const Workload& workload,
                                      const ExecutionResult& result) {
    return DeadlineAnalyzer().analyze(workload, result);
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

// ---------------------------------------------------------------------------
// Analysis <-> execution feasibility agreement
// ---------------------------------------------------------------------------

TEST(Phase17IntegrationTest, SchedulableWorkloadMeetsAllDeadlines) {
    // u = 0.25, 0.25, 0.5 on m = 2: U = 1.0 <= bound = 1.5 -> SCHEDULABLE.
    // G-EDF must then meet every deadline in the real simulation.
    Workload workload = makeWorkload({
        makeTask(1, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(3, 0, 2, 2, {{PhaseType::CPU, 1}}),
    });

    const auto analysis = analyzeGlobal(workload, 2);
    ASSERT_EQ(analysis.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(analysis.utilization, 1.0);
    EXPECT_DOUBLE_EQ(analysis.bound, 1.5);

    const ExecutionResult result = runPhase16(workload, 2);
    const auto deadlines = deadlineSummary(workload, result);

    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0u);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.completionTime(3), 1);  // T3 (absolute deadline 2) first
    EXPECT_EQ(result.completionTime(1), 1);
    EXPECT_EQ(result.completionTime(2), 2);
}

TEST(Phase17IntegrationTest, OverloadedWorkloadMissesAsPredicted) {
    // u = 1.2 per task, U = 2.4 > m = 1 -> NOT_SCHEDULABLE; the necessary
    // condition is violated and the single-core G-EDF execution must miss.
    Workload workload = makeWorkload({
        makeTask(1, 0, 5, 5, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 5, 5, {{PhaseType::CPU, 6}}),
    });

    const auto analysis = analyzeGlobal(workload, 1);
    ASSERT_EQ(analysis.status, SchedulabilityStatus::NOT_SCHEDULABLE);

    const ExecutionResult result = runPhase16(workload, 1);
    const auto deadlines = deadlineSummary(workload, result);

    EXPECT_FALSE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 2u);
    // Both tasks do eventually complete on the single core; only their
    // deadlines are missed, which is exactly what the analysis predicts.
    EXPECT_TRUE(result.allCompleted());
}

TEST(Phase17IntegrationTest, BoundExceededButExecutionFeasible) {
    // u = 0.9, 0.9, 0.15 on m = 2: U = 1.95 <= m but bound = 1.1 is
    // exceeded -> NOT_PROVEN. The capacity bound is sufficient-only; the
    // actual G-EDF simulation still meets all deadlines here.
    Workload workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 9}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 9}}),
        makeTask(3, 0, 20, 20, {{PhaseType::CPU, 3}}),
    });

    const auto analysis = analyzeGlobal(workload, 2);
    ASSERT_EQ(analysis.status, SchedulabilityStatus::NOT_PROVEN);

    const ExecutionResult result = runPhase16(workload, 2);
    const auto deadlines = deadlineSummary(workload, result);

    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0u);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.completionTime(1), 9);
    EXPECT_EQ(result.completionTime(2), 9);
    EXPECT_EQ(result.completionTime(3), 12);
}

TEST(Phase17IntegrationTest, NecessaryViolationButInstanceMeetsDeadlines) {
    // u = 0.7 per task, U = 2.1 > m = 2 -> NOT_SCHEDULABLE as a worst-case
    // bound on the periodic model. With a late-staggered arrival the
    // one-shot simulation still completes every job within its deadline:
    // worst-case analysis is strict, and the verdict stays honest.
    Workload workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 7}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 7}}),
        makeTask(3, 20, 10, 10, {{PhaseType::CPU, 7}}),
    });

    const auto analysis = analyzeGlobal(workload, 2);
    ASSERT_EQ(analysis.status, SchedulabilityStatus::NOT_SCHEDULABLE);
    EXPECT_DOUBLE_EQ(analysis.utilization, 2.1);

    const ExecutionResult result = runPhase16(workload, 2);
    const auto deadlines = deadlineSummary(workload, result);

    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0u);
    EXPECT_EQ(result.completionTime(1), 7);
    EXPECT_EQ(result.completionTime(2), 7);
    EXPECT_EQ(result.completionTime(3), 27);
}

TEST(Phase17IntegrationTest, MoreProcessorsThanTasksStillScheduled) {
    Workload workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 5}}),
    });

    const auto analysis = analyzeGlobal(workload, 8);
    ASSERT_EQ(analysis.status, SchedulabilityStatus::SCHEDULABLE);

    const ExecutionResult result = runPhase16(workload, 8);
    const auto deadlines = deadlineSummary(workload, result);

    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_TRUE(result.allCompleted());
    // Both tasks run from t=0, one per core.
    EXPECT_EQ(result.completionTime(1), 3);
    EXPECT_EQ(result.completionTime(2), 5);
}

TEST(Phase17IntegrationTest, EmptyWorkloadTriviallySchedulable) {
    Workload workload;

    const auto analysis = analyzeGlobal(workload, 2);
    ASSERT_EQ(analysis.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_DOUBLE_EQ(analysis.utilization, 0.0);

    const ExecutionResult result = runPhase16(workload, 2);
    const auto deadlines = deadlineSummary(workload, result);

    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_TRUE(result.trace().empty());
}

// ---------------------------------------------------------------------------
// Analysis invariants and execution consistency
// ---------------------------------------------------------------------------

TEST(Phase17IntegrationTest, AnalysisAndExecutionDeterministic) {
    Workload workload = makeWorkload({
        makeTask(1, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 6, 6, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, 8, 8, {{PhaseType::CPU, 3}}),
    });

    const auto analysisA = analyzeGlobal(workload, 2);
    const auto analysisB = analyzeGlobal(workload, 2);
    EXPECT_EQ(analysisA.status, analysisB.status);
    EXPECT_DOUBLE_EQ(analysisA.utilization, analysisB.utilization);
    EXPECT_DOUBLE_EQ(analysisA.bound, analysisB.bound);
    EXPECT_EQ(analysisA.reason, analysisB.reason);

    const ExecutionResult resultA = runPhase16(workload, 2);
    const ExecutionResult resultB = runPhase16(workload, 2);
    EXPECT_TRUE(tracesEqual(resultA, resultB));
    EXPECT_EQ(resultA.globalDecisions(), resultB.globalDecisions());
}

TEST(Phase17IntegrationTest, ConservationAndMetricsConsistency) {
    // u: 0.25, 1/3, 3/8 on m = 2: U = 0.95833... <= bound = 1.6666...
    Workload workload = makeWorkload({
        makeTask(1, 0, 4, 4, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 6, 6, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, 8, 8, {{PhaseType::CPU, 3}}),
    });

    const auto analysis = analyzeGlobal(workload, 2);
    ASSERT_EQ(analysis.status, SchedulabilityStatus::SCHEDULABLE);

    const ExecutionResult result = runPhase16(workload, 2);
    const auto deadlines = deadlineSummary(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);

    // Conservation: every CPU unit of every task was executed exactly once.
    std::map<int, long long> executed;
    bool overlapFree = true;
    for (const auto& task : workload) {
        executed[task.getId()] = 0;
    }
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
                    overlapFree = false;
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
                    break;
                }
                if (runningOn[id] != core) {
                    overlapFree = false;
                }
                executed[id] += event.endTime - runningSince[id];
                runningOn[id] = -1;
                break;
            }
            default:
                break;
        }
    }
    EXPECT_TRUE(overlapFree);
    for (const auto& task : workload) {
        EXPECT_EQ(executed[task.getId()], cpuTimeOf(task))
            << "task " << task.getId() << " executed incorrectly";
    }

    long long totalCpu = 0;
    for (const auto& task : workload) {
        totalCpu += cpuTimeOf(task);
    }
    EXPECT_EQ(result.cpuBusyTime(), totalCpu);

    const auto& perCore = result.perCoreMetrics();
    long long perCoreBusySum = 0;
    for (const auto& pc : perCore) {
        perCoreBusySum += pc.busyTime;
    }
    EXPECT_EQ(perCoreBusySum, result.cpuBusyTime());
    EXPECT_EQ(result.cpuBusyTime() + result.cpuIdleTime(),
              result.totalTime() * static_cast<long long>(result.coreCount()));

    // Real global-queue behaviour on 2 cores with a schedulable workload.
    EXPECT_EQ(countEvents(result, EventType::TASK_MIGRATED), 0u);
    EXPECT_EQ(result.totalMigrations(), 0);
    EXPECT_EQ(result.globalQueueMaxLength(), 3);
    EXPECT_EQ(result.globalQueueTotalEnqueues(), 3);
    EXPECT_GE(result.globalDecisions().size(), 3u);
}