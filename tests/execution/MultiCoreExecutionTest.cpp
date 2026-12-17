#include <gtest/gtest.h>

#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "src/core/Task.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/realtime/DeadlineAnalyzer.h"
#include "src/scheduler/Scheduler.h"
#include "src/scheduler/FCFSScheduler.h"
#include "src/scheduler/SJFScheduler.h"
#include "src/scheduler/PriorityScheduler.h"
#include "src/scheduler/RoundRobinScheduler.h"
#include "src/scheduler/EDFScheduler.h"
#include "src/scheduler/RMScheduler.h"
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

Task makeTask(int id, int arrival, std::initializer_list<std::pair<PhaseType, int>> phases) {
    Task task(id, arrival);
    for (const auto& [type, duration] : phases) {
        task.addPhase(type, duration);
    }
    return task;
}

Task makeTask(int id, int arrival, int priority, int deadline, int period,
              std::initializer_list<std::pair<PhaseType, int>> phases) {
    Task task(id, arrival, priority, deadline, period);
    for (const auto& [type, duration] : phases) {
        task.addPhase(type, duration);
    }
    return task;
}

ExecutionEngine makeEngine(const Workload& workload,
                           std::unique_ptr<Scheduler> scheduler,
                           std::size_t cores) {
    return ExecutionEngine(workload, std::move(scheduler), cores);
}

// Returns the core IDs of all CPU_STARTED events at a given time.
std::vector<int> startedCores(const ExecutionResult& result, int time) {
    std::vector<int> cores;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED && event.startTime == time) {
            if (event.coreId.has_value()) {
                cores.push_back(*event.coreId);
            }
        }
    }
    return cores;
}

// Returns the task ID of the CPU_STARTED event on a given core at a time.
std::optional<int> taskStartedOn(const ExecutionResult& result, int core,
                                 int time) {
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED && event.startTime == time &&
            event.coreId.has_value() && *event.coreId == core) {
            return event.taskId;
        }
    }
    return std::nullopt;
}

std::size_t countEvents(const ExecutionResult& result, EventType type) {
    std::size_t count = 0;
    for (const auto& event : result.trace()) {
        if (event.type == type) {
            ++count;
        }
    }
    return count;
}

// Invariant check: a task must never execute on two cores at overlapping
// times. Every CPU_STARTED must be terminated by a CPU_COMPLETED or
// PREEMPTED on the SAME core, and consecutive bursts of a task must not
// overlap.
void expectNoTaskRunsOnTwoCores(const ExecutionResult& result) {
    std::map<int, int> burstStart;
    std::map<int, int> burstCore;
    std::map<int, std::vector<std::pair<int, int>>> intervals;

    for (const auto& event : result.trace()) {
        if (!event.taskId.has_value()) {
            continue;
        }
        const int id = *event.taskId;
        if (event.type == EventType::CPU_STARTED) {
            ASSERT_FALSE(burstCore.count(id))
                << "task " << id << " started a second burst while running";
            burstStart[id] = event.startTime;
            ASSERT_TRUE(event.coreId.has_value());
            burstCore[id] = *event.coreId;
        } else if (event.type == EventType::CPU_COMPLETED ||
                   event.type == EventType::PREEMPTED) {
            if (burstCore.count(id)) {
                ASSERT_TRUE(event.coreId.has_value());
                EXPECT_EQ(burstCore[id], *event.coreId)
                    << "task " << id << " ended its burst on a different core";
                intervals[id].push_back(
                    {burstStart[id], event.endTime});
                burstCore.erase(id);
            }
        }
    }

    for (const auto& [id, list] : intervals) {
        for (std::size_t i = 0; i + 1 < list.size(); ++i) {
            EXPECT_LE(list[i].second, list[i + 1].first)
                << "task " << id << " CPU bursts overlap on different cores";
        }
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Single-core regression: the generalized engine must reproduce the
// Phase 4-8 single-CPU behavior exactly.
// ---------------------------------------------------------------------------

TEST(MultiCoreExecutionTest, SingleCoreMatchesExistingBehavior) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 4}, {PhaseType::CPU, 3}}),
        makeTask(2, 2, {{PhaseType::CPU, 5}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 1);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 11);
    EXPECT_EQ(result.cpuBusyTime(), 11);
    EXPECT_EQ(result.cpuIdleTime(), 0);
    EXPECT_EQ(result.completionTime(1), 11);
    EXPECT_EQ(result.completionTime(2), 8);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.coreCount(), 1u);
}

TEST(MultiCoreExecutionTest, SingleCoreTraceOrderPreserved) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 1}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 1);
    const auto result = engine.run();

    // ARRIVED, CPU_STARTED, CPU_COMPLETED, IO_STARTED, CPU_IDLE,
    // IO_COMPLETED, TASK_COMPLETED
    ASSERT_EQ(result.trace().size(), 7u);
    EXPECT_EQ(result.trace()[0].type, EventType::TASK_ARRIVED);
    EXPECT_EQ(result.trace()[1].type, EventType::CPU_STARTED);
    EXPECT_EQ(result.trace()[1].coreId, 0);
    EXPECT_EQ(result.trace()[2].type, EventType::CPU_COMPLETED);
    EXPECT_EQ(result.trace()[3].type, EventType::IO_STARTED);
    EXPECT_EQ(result.trace()[4].type, EventType::CPU_IDLE);
    EXPECT_EQ(result.trace()[5].type, EventType::IO_COMPLETED);
    EXPECT_EQ(result.trace()[6].type, EventType::TASK_COMPLETED);
}

// ---------------------------------------------------------------------------
// Basic multi-core execution
// ---------------------------------------------------------------------------

TEST(MultiCoreExecutionTest, TwoCoresRunSimultaneously) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, {{PhaseType::CPU, 4}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 6);
    EXPECT_EQ(result.cpuBusyTime(), 10);
    // Core 1 is idle in [4, 6) after T2 completes.
    EXPECT_EQ(result.cpuIdleTime(), 2);

    // Both tasks must start at time 0 on different cores.
    const auto cores = startedCores(result, 0);
    ASSERT_EQ(cores.size(), 2u);
    EXPECT_EQ(cores[0], 0);
    EXPECT_EQ(cores[1], 1);

    EXPECT_EQ(taskStartedOn(result, 0, 0), 1);
    EXPECT_EQ(taskStartedOn(result, 1, 0), 2);

    EXPECT_EQ(result.completionTime(1), 6);
    EXPECT_EQ(result.completionTime(2), 4);
}

TEST(MultiCoreExecutionTest, MoreCoresThanTasksUseLowestCores) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 5}}),
        makeTask(2, 0, {{PhaseType::CPU, 5}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 4);
    const auto result = engine.run();

    const auto cores = startedCores(result, 0);
    ASSERT_EQ(cores.size(), 2u);
    EXPECT_EQ(cores[0], 0);
    EXPECT_EQ(cores[1], 1);

    EXPECT_EQ(result.completionTime(1), 5);
    EXPECT_EQ(result.completionTime(2), 5);
    EXPECT_EQ(result.totalTime(), 5);
}

TEST(MultiCoreExecutionTest, SingleTaskUsesExactlyOneCore) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 5}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 4);
    const auto result = engine.run();

    const auto cores = startedCores(result, 0);
    ASSERT_EQ(cores.size(), 1u);
    EXPECT_EQ(cores[0], 0);
    EXPECT_EQ(result.completionTime(1), 5);
}

TEST(MultiCoreExecutionTest, MoreTasksThanCores) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, {{PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    EXPECT_EQ(result.completionTime(1), 2);
    EXPECT_EQ(result.completionTime(2), 2);
    EXPECT_EQ(result.completionTime(3), 4);
    EXPECT_EQ(result.totalTime(), 4);
    EXPECT_EQ(result.cpuBusyTime(), 6);
}

// ---------------------------------------------------------------------------
// Deterministic core assignment per scheduler
// ---------------------------------------------------------------------------

TEST(MultiCoreExecutionTest, FillsCoresInSchedulerOrderLowestCoreFirst) {
    // Two tasks arrive together; the scheduler's first choice must go to
    // core 0 and its second choice to core 1.
    auto workload = makeWorkload({
        makeTask(1, 0, 1, 10, 10, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, 3, 5, 5, {{PhaseType::CPU, 2}}),
    });

    // Priority: task 2 (priority 3) is the first choice.
    auto priority = makeEngine(workload, std::make_unique<PriorityScheduler>(), 2);
    const auto priorityResult = priority.run();
    EXPECT_EQ(taskStartedOn(priorityResult, 0, 0), 2);
    EXPECT_EQ(taskStartedOn(priorityResult, 1, 0), 1);

    // EDF: task 2 (deadline 5) is the first choice.
    auto edf = makeEngine(workload, std::make_unique<EDFScheduler>(), 2);
    const auto edfResult = edf.run();
    EXPECT_EQ(taskStartedOn(edfResult, 0, 0), 2);
    EXPECT_EQ(taskStartedOn(edfResult, 1, 0), 1);

    // RM: task 2 (period 5) is the first choice.
    auto rm = makeEngine(workload, std::make_unique<RMScheduler>(), 2);
    const auto rmResult = rm.run();
    EXPECT_EQ(taskStartedOn(rmResult, 0, 0), 2);
    EXPECT_EQ(taskStartedOn(rmResult, 1, 0), 1);
}

TEST(MultiCoreExecutionTest, SjfFillsCoresByBurstLength) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 5}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload, std::make_unique<SJFScheduler>(), 2);
    const auto result = engine.run();

    // Shortest burst first -> task 2 on the lowest core.
    EXPECT_EQ(taskStartedOn(result, 0, 0), 2);
    EXPECT_EQ(taskStartedOn(result, 1, 0), 1);
    EXPECT_EQ(result.completionTime(2), 2);
    EXPECT_EQ(result.completionTime(1), 5);
}

TEST(MultiCoreExecutionTest, FcfsFillsCoresByArrival) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 2}}),
        makeTask(2, 1, {{PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload, std::make_unique<FCFSScheduler>(), 2);
    const auto result = engine.run();

    EXPECT_EQ(taskStartedOn(result, 0, 0), 1);
    EXPECT_EQ(taskStartedOn(result, 1, 1), 2);
    EXPECT_EQ(result.completionTime(1), 2);
    EXPECT_EQ(result.completionTime(2), 3);
}

// ---------------------------------------------------------------------------
// Preemption in the multi-core model
// ---------------------------------------------------------------------------

TEST(MultiCoreExecutionTest, RoundRobinPreemptsBothCores) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, {{PhaseType::CPU, 4}}),
    });
    auto engine = makeEngine(
        workload, std::make_unique<RoundRobinScheduler>(2), 2);
    const auto result = engine.run();

    // Each core preempts its task once at t=2; no CPU work is lost.
    EXPECT_EQ(countEvents(result, EventType::PREEMPTED), 2u);
    EXPECT_EQ(result.completionTime(1), 4);
    EXPECT_EQ(result.completionTime(2), 4);
    EXPECT_EQ(result.cpuBusyTime(), 8);
    EXPECT_EQ(result.totalTime(), 4);
}

TEST(MultiCoreExecutionTest, PreemptedTaskRetainsRemainingWorkSingleCore) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 3}}),
    });
    auto engine = makeEngine(
        workload, std::make_unique<RoundRobinScheduler>(1), 1);
    const auto result = engine.run();

    EXPECT_EQ(countEvents(result, EventType::PREEMPTED), 2u);
    EXPECT_EQ(result.completionTime(1), 3);
    EXPECT_EQ(result.cpuBusyTime(), 3);
}

// ---------------------------------------------------------------------------
// CPU + I/O behaviour across cores
// ---------------------------------------------------------------------------

TEST(MultiCoreExecutionTest, CpuIoThenRedispatchesToFreeCore) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 2}, {PhaseType::CPU, 3}}),
        makeTask(2, 0, {{PhaseType::CPU, 3}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    EXPECT_EQ(result.completionTime(2), 3);
    EXPECT_EQ(result.completionTime(1), 8);
    EXPECT_EQ(result.totalTime(), 8);
    EXPECT_EQ(result.cpuBusyTime(), 9);
    // Core 1 idles from t=3 (T2 done) to t=8; core 0 idles [3, 5) during I/O.
    EXPECT_EQ(result.cpuIdleTime(), 7);
}

TEST(MultiCoreExecutionTest, AllTasksWaitingIoLeavesCoresIdle) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 1}, {PhaseType::IO, 2}}),
        makeTask(2, 0, {{PhaseType::CPU, 1}, {PhaseType::IO, 2}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 3);
    EXPECT_EQ(result.cpuBusyTime(), 2);
    // Both cores are idle during [1, 3).
    EXPECT_EQ(result.cpuIdleTime(), 4);
    EXPECT_EQ(result.completionTime(1), 3);
    EXPECT_EQ(result.completionTime(2), 3);
}

TEST(MultiCoreExecutionTest, SimultaneousIoCompletionsReturnToReady) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 3}, {PhaseType::CPU, 2}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 3}, {PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    EXPECT_EQ(countEvents(result, EventType::IO_COMPLETED), 2u);
    EXPECT_EQ(result.completionTime(1), 7);
    EXPECT_EQ(result.completionTime(2), 7);
    EXPECT_EQ(result.totalTime(), 7);
}

TEST(MultiCoreExecutionTest, TaskMigratesToAnotherCoreAfterIo) {
    // T1's second CPU burst must run on whichever core is free at t=3
    // (core 1), proving tasks may be redispatched to any eligible core and
    // never run on two cores at once.
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 1}, {PhaseType::CPU, 2}}),
        makeTask(2, 0, {{PhaseType::CPU, 3}}),
        makeTask(3, 0, {{PhaseType::CPU, 3}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    // T1 on core 0 [0,2); after I/O it resumes at t=3 (core 1 is free).
    EXPECT_EQ(taskStartedOn(result, 0, 0), 1);
    EXPECT_EQ(taskStartedOn(result, 1, 3), 1);
    EXPECT_EQ(result.completionTime(1), 5);
    expectNoTaskRunsOnTwoCores(result);
}

TEST(MultiCoreExecutionTest, MultipleAlternatingPhasesAcrossCores) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 1}, {PhaseType::IO, 1}, {PhaseType::CPU, 1}, {PhaseType::IO, 1}, {PhaseType::CPU, 1}}),
        makeTask(2, 0, {{PhaseType::CPU, 1}, {PhaseType::IO, 1}, {PhaseType::CPU, 1}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    EXPECT_EQ(result.completionTime(2), 3);
    EXPECT_EQ(result.completionTime(1), 5);
    EXPECT_EQ(result.totalTime(), 5);
    expectNoTaskRunsOnTwoCores(result);
}

TEST(MultiCoreExecutionTest, LeadingIoPhaseDoesNotUseCores) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::IO, 3}, {PhaseType::CPU, 2}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    // Task 1 waits on I/O until t=3, then runs on a free core.
    EXPECT_EQ(result.completionTime(2), 2);
    EXPECT_EQ(result.completionTime(1), 5);
    EXPECT_EQ(result.cpuBusyTime(), 4);
    // Core 0 idles [2, 3); core 1 is never used -> idle for the whole run.
    EXPECT_EQ(result.cpuIdleTime(), 6);
}

// ---------------------------------------------------------------------------
// Edge cases and validation
// ---------------------------------------------------------------------------

TEST(MultiCoreExecutionTest, EmptyWorkloadWithCores) {
    Workload workload;
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 4);
    const auto result = engine.run();

    EXPECT_EQ(result.coreCount(), 4u);
    EXPECT_EQ(result.taskCount(), 0u);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 0);
    EXPECT_EQ(result.cpuBusyTime(), 0);
    EXPECT_EQ(result.cpuIdleTime(), 0);
    EXPECT_TRUE(result.trace().empty());
}

TEST(MultiCoreExecutionTest, ZeroCoresRejected) {
    auto workload = makeWorkload({makeTask(1, 0, {{PhaseType::CPU, 2}})});
    EXPECT_THROW(makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 0),
                 std::invalid_argument);
}

TEST(MultiCoreExecutionTest, TooManyCoresRejected) {
    auto workload = makeWorkload({makeTask(1, 0, {{PhaseType::CPU, 2}})});
    EXPECT_THROW(makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(),
                            kMaxSimulatedCores + 1),
                 std::invalid_argument);
}

TEST(MultiCoreExecutionTest, NullSchedulerRejected) {
    auto workload = makeWorkload({makeTask(1, 0, {{PhaseType::CPU, 2}})});
    EXPECT_THROW(makeEngine(workload, nullptr, 2), std::invalid_argument);
}

TEST(MultiCoreExecutionTest, DuplicateTaskIdsRejected) {
    Task a(1, 0);
    a.addPhase(PhaseType::CPU, 2);
    Task b(1, 1);
    b.addPhase(PhaseType::CPU, 3);
    Workload workload;
    workload.addTask(a);
    workload.addTask(b);
    EXPECT_THROW(makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2),
                 std::logic_error);
}

TEST(MultiCoreExecutionTest, TaskWithoutPhasesRejected) {
    Workload workload;
    workload.addTask(Task(1, 0));
    EXPECT_THROW(makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2),
                 std::logic_error);
}

TEST(MultiCoreExecutionTest, SameArrivalTimeDeterministic) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, {{PhaseType::CPU, 2}}),
        makeTask(4, 0, {{PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    EXPECT_EQ(taskStartedOn(result, 0, 0), 1);
    EXPECT_EQ(taskStartedOn(result, 1, 0), 2);
    EXPECT_EQ(result.completionTime(1), 2);
    EXPECT_EQ(result.completionTime(2), 2);
    EXPECT_EQ(result.completionTime(3), 4);
    EXPECT_EQ(result.completionTime(4), 4);
    EXPECT_EQ(result.totalTime(), 4);
}

// ---------------------------------------------------------------------------
// Determinism and scheduler integration
// ---------------------------------------------------------------------------

TEST(MultiCoreExecutionTest, RepeatedExecutionIsDeterministic) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 2}, {PhaseType::CPU, 2}}),
        makeTask(2, 2, {{PhaseType::CPU, 4}}),
        makeTask(3, 1, {{PhaseType::CPU, 2}, {PhaseType::IO, 1}, {PhaseType::CPU, 1}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 3);

    const auto first = engine.run();
    const auto second = engine.run();

    ASSERT_EQ(first.trace().size(), second.trace().size());
    for (std::size_t i = 0; i < first.trace().size(); ++i) {
        EXPECT_EQ(first.trace()[i].taskId, second.trace()[i].taskId);
        EXPECT_EQ(first.trace()[i].type, second.trace()[i].type);
        EXPECT_EQ(first.trace()[i].startTime, second.trace()[i].startTime);
        EXPECT_EQ(first.trace()[i].endTime, second.trace()[i].endTime);
        EXPECT_EQ(first.trace()[i].coreId, second.trace()[i].coreId);
    }
    EXPECT_EQ(first.totalTime(), second.totalTime());
    EXPECT_EQ(first.cpuBusyTime(), second.cpuBusyTime());
    EXPECT_EQ(first.cpuIdleTime(), second.cpuIdleTime());
}

TEST(MultiCoreExecutionTest, AllSchedulersCompleteOnTwoCores) {
    // A workload exercising every scheduler dimension: distinct arrivals,
    // priorities, deadlines, periods, and mixed CPU/I/O phases.
    const auto workload = makeWorkload({
        makeTask(1, 0, 3, 10, 10, {{PhaseType::CPU, 4}, {PhaseType::IO, 2}, {PhaseType::CPU, 2}}),
        makeTask(2, 0, 1, 15, 15, {{PhaseType::CPU, 3}, {PhaseType::IO, 3}, {PhaseType::CPU, 3}}),
        makeTask(3, 0, 2, 20, 20, {{PhaseType::CPU, 5}}),
        makeTask(4, 3, 4, 12, 12, {{PhaseType::CPU, 2}, {PhaseType::IO, 1}, {PhaseType::CPU, 2}}),
    });

    const std::vector<std::string> schedulerNames = {
        "lowestid", "fcfs", "sjf", "priority", "rr", "edf", "rm",
    };

    for (const auto& name : schedulerNames) {
        std::unique_ptr<Scheduler> scheduler;
        if (name == "lowestid") {
            scheduler = std::make_unique<LowestTaskIdScheduler>();
        } else if (name == "fcfs") {
            scheduler = std::make_unique<FCFSScheduler>();
        } else if (name == "sjf") {
            scheduler = std::make_unique<SJFScheduler>();
        } else if (name == "priority") {
            scheduler = std::make_unique<PriorityScheduler>();
        } else if (name == "rr") {
            scheduler = std::make_unique<RoundRobinScheduler>(2);
        } else if (name == "edf") {
            scheduler = std::make_unique<EDFScheduler>();
        } else {
            scheduler = std::make_unique<RMScheduler>();
        }

        const auto engine = makeEngine(workload, std::move(scheduler), 2);
        const auto result = engine.run();
        EXPECT_TRUE(result.allCompleted())
            << "workload not completed under " << name;
        EXPECT_GT(result.totalTime(), 0);
        EXPECT_EQ(result.cpuBusyTime() + result.cpuIdleTime(),
                  result.totalTime() * static_cast<int>(result.coreCount()))
            << "busy + idle must equal time * cores under " << name;
    }
}

// ---------------------------------------------------------------------------
// Hardening: resource conservation, trace invariants, and simultaneous events
// ---------------------------------------------------------------------------

TEST(MultiCoreExecutionTest, CpuWorkIsConservedAcrossCores) {
    // The sum of all CPU phase durations must equal the total time the cores
    // report as busy, and no CPU work may be created or destroyed.
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 2}, {PhaseType::CPU, 3}}),
        makeTask(2, 0, {{PhaseType::CPU, 5}, {PhaseType::IO, 1}, {PhaseType::CPU, 2}}),
        makeTask(3, 2, {{PhaseType::CPU, 4}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 3);
    const auto result = engine.run();

    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 8);
    // CPU work: T1=6, T2=7, T3=4 -> 17.
    EXPECT_EQ(result.cpuBusyTime(), 17);
    EXPECT_EQ(result.cpuIdleTime(), 7);

    int busySum = 0;
    int idleSum = 0;
    for (const auto& metrics : result.perCoreMetrics()) {
        busySum += metrics.busyTime;
        idleSum += metrics.idleTime;
        EXPECT_EQ(metrics.busyTime + metrics.idleTime, result.totalTime())
            << "each core must account the full timeline";
    }
    EXPECT_EQ(busySum, result.cpuBusyTime());
    EXPECT_EQ(idleSum, result.cpuIdleTime());
}

TEST(MultiCoreExecutionTest, TraceTimestampsNeverMoveBackward) {
    // The event trace is emitted in chronological order on every core.
    // startTime >= 0, endTime >= startTime, and neither ever regresses.
    auto workload = makeWorkload({
        makeTask(1, 0, 3, 10, 10, {{PhaseType::CPU, 4}, {PhaseType::IO, 2}, {PhaseType::CPU, 2}}),
        makeTask(2, 0, 1, 15, 15, {{PhaseType::CPU, 3}, {PhaseType::IO, 3}, {PhaseType::CPU, 3}}),
        makeTask(3, 0, 2, 20, 20, {{PhaseType::CPU, 5}}),
        makeTask(4, 3, 4, 12, 12, {{PhaseType::CPU, 2}, {PhaseType::IO, 1}, {PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(
        workload, std::make_unique<RoundRobinScheduler>(2), 2);
    const auto result = engine.run();

    ASSERT_FALSE(result.trace().empty());
    int prevStart = -1;
    int prevEnd = -1;
    for (std::size_t i = 0; i < result.trace().size(); ++i) {
        const auto& event = result.trace()[i];
        EXPECT_GE(event.startTime, 0) << "event " << i;
        EXPECT_GE(event.endTime, event.startTime) << "event " << i;
        EXPECT_GE(event.startTime, prevStart) << "startTime regressed at " << i;
        EXPECT_GE(event.endTime, prevEnd) << "endTime regressed at " << i;
        prevStart = event.startTime;
        prevEnd = event.endTime;
    }
}

TEST(MultiCoreExecutionTest, SimultaneousCpuCompletionsAcrossCores) {
    // Three equal CPU tasks on two cores: the two ready tasks complete at the
    // same timestamp, then the third runs next.
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, {{PhaseType::CPU, 3}}),
        makeTask(3, 0, {{PhaseType::CPU, 3}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2);
    const auto result = engine.run();

    std::size_t completionsAt3 = 0;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_COMPLETED && event.startTime == 3) {
            ++completionsAt3;
        }
    }
    EXPECT_EQ(completionsAt3, 2u);
    EXPECT_EQ(result.completionTime(1), 3);
    EXPECT_EQ(result.completionTime(2), 3);
    EXPECT_EQ(result.completionTime(3), 6);
    EXPECT_EQ(result.totalTime(), 6);
    EXPECT_EQ(result.cpuBusyTime(), 9);
}

TEST(MultiCoreExecutionTest, QuantumBoundaryPreemptionOnlyWhenBurstExceedsQuantum) {
    // quantum == remaining: no preemption, the task finishes inside the slice.
    {
        auto workload = makeWorkload({makeTask(1, 0, {{PhaseType::CPU, 4}})});
        auto engine = makeEngine(
            workload, std::make_unique<RoundRobinScheduler>(4), 1);
        const auto result = engine.run();
        EXPECT_EQ(countEvents(result, EventType::PREEMPTED), 0u);
        EXPECT_EQ(result.completionTime(1), 4);
        EXPECT_EQ(result.cpuBusyTime(), 4);
    }

    // quantum > remaining: also no preemption.
    {
        auto workload = makeWorkload({makeTask(1, 0, {{PhaseType::CPU, 4}})});
        auto engine = makeEngine(
            workload, std::make_unique<RoundRobinScheduler>(5), 1);
        const auto result = engine.run();
        EXPECT_EQ(countEvents(result, EventType::PREEMPTED), 0u);
        EXPECT_EQ(result.completionTime(1), 4);
    }

    // quantum < remaining: exactly one preemption; the tail burst fits inside
    // the quantum and finishes without a second preemption.
    {
        auto workload = makeWorkload({makeTask(1, 0, {{PhaseType::CPU, 6}})});
        auto engine = makeEngine(
            workload, std::make_unique<RoundRobinScheduler>(4), 1);
        const auto result = engine.run();
        EXPECT_EQ(countEvents(result, EventType::PREEMPTED), 1u);
        EXPECT_EQ(result.completionTime(1), 6);
        EXPECT_EQ(result.cpuBusyTime(), 6);
    }
}

TEST(MultiCoreExecutionTest, IdenticalMetricTiesBreakByLowestTaskId) {
    // Tasks indistinguishable by every scheduler metric (identical arrival,
    // priority, deadline, period, and burst) must still resolve to a
    // deterministic assignment: lowest ID on the lowest free core.
    auto workload = makeWorkload({
        makeTask(1, 0, 2, 10, 10, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, 2, 10, 10, {{PhaseType::CPU, 2}}),
    });

    EXPECT_EQ(taskStartedOn(
                  makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2).run(), 0, 0), 1);
    EXPECT_EQ(taskStartedOn(
                  makeEngine(workload, std::make_unique<FCFSScheduler>(), 2).run(), 0, 0), 1);
    EXPECT_EQ(taskStartedOn(
                  makeEngine(workload, std::make_unique<SJFScheduler>(), 2).run(), 0, 0), 1);
    EXPECT_EQ(taskStartedOn(
                  makeEngine(workload, std::make_unique<PriorityScheduler>(), 2).run(), 0, 0), 1);
    EXPECT_EQ(taskStartedOn(
                  makeEngine(workload, std::make_unique<EDFScheduler>(), 2).run(), 0, 0), 1);
    EXPECT_EQ(taskStartedOn(
                  makeEngine(workload, std::make_unique<RMScheduler>(), 2).run(), 0, 0), 1);
    EXPECT_EQ(taskStartedOn(
                  makeEngine(workload, std::make_unique<RoundRobinScheduler>(4), 2).run(), 0, 0), 1);
}

TEST(MultiCoreExecutionTest, SimultaneousArrivalAndCompletionDispatchInSameStep) {
    // T2 arrives at the exact timestamp T1 finishes. The engine must make T2
    // eligible within the same simulation step (arrivals precede dispatch).
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 2}}),
        makeTask(2, 2, {{PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 1);
    const auto result = engine.run();

    EXPECT_EQ(taskStartedOn(result, 0, 2), 2);
    EXPECT_EQ(result.completionTime(1), 2);
    EXPECT_EQ(result.completionTime(2), 4);
    EXPECT_EQ(result.totalTime(), 4);
    EXPECT_EQ(result.cpuBusyTime(), 4);
}

TEST(MultiCoreExecutionTest, PreemptionAndCompletionAtSameTimestamp) {
    // T1 (RR, q=2) is preempted at t=2 exactly when T2 completes on the other
    // core. Both simultaneous events are handled in one deterministic step.
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 5}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(
        workload, std::make_unique<RoundRobinScheduler>(2), 2);
    const auto result = engine.run();

    ASSERT_EQ(countEvents(result, EventType::PREEMPTED), 2u);
    std::size_t preemptAt2 = 0;
    std::size_t completeAt2 = 0;
    for (const auto& event : result.trace()) {
        if (event.startTime != 2) {
            continue;
        }
        if (event.type == EventType::PREEMPTED) {
            ++preemptAt2;
        }
        if (event.type == EventType::CPU_COMPLETED) {
            ++completeAt2;
        }
    }
    EXPECT_EQ(preemptAt2, 1u);
    EXPECT_EQ(completeAt2, 1u);
    EXPECT_EQ(result.completionTime(2), 2);
    EXPECT_EQ(result.completionTime(1), 5);
    EXPECT_EQ(result.totalTime(), 5);
    EXPECT_EQ(result.cpuBusyTime(), 7);
}

TEST(MultiCoreExecutionTest, DeadlineMetOnlyWhenCoresProvideCapacity) {
    // Two tasks whose CPU work exceeds a single core's capacity miss their
    // deadlines on 1 core but meet them when 2 cores run them in parallel.
    auto workload = makeWorkload({
        makeTask(1, 0, 1, 8, 10, {{PhaseType::CPU, 5}}),
        makeTask(2, 0, 1, 8, 10, {{PhaseType::CPU, 5}}),
    });

    const DeadlineAnalyzer analyzer;

    const auto single =
        makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 1).run();
    const auto singleDeadlines = analyzer.analyze(workload, single);
    EXPECT_FALSE(singleDeadlines.allDeadlinesMet);
    EXPECT_EQ(singleDeadlines.missedCount, 1u);
    EXPECT_EQ(single.completionTime(1), 5);
    EXPECT_EQ(single.completionTime(2), 10);

    const auto dual =
        makeEngine(workload, std::make_unique<LowestTaskIdScheduler>(), 2).run();
    const auto dualDeadlines = analyzer.analyze(workload, dual);
    EXPECT_TRUE(dualDeadlines.allDeadlinesMet);
    EXPECT_EQ(dualDeadlines.missedCount, 0u);
    EXPECT_EQ(dual.completionTime(1), 5);
    EXPECT_EQ(dual.completionTime(2), 5);
}

TEST(MultiCoreExecutionTest, DeadlineConsistencyOnMultiCoreEngine) {
    // Regression for the observed manual-output inconsistency: deadline
    // analysis must report the deadline derived from the Task model
    // (arrival + relative deadline) and judge completion against it. Task 2
    // has arrival 5 and deadline 15, so its absolute deadline is 20 - never
    // a stale, copied, or default value.
    const DeadlineAnalyzer analyzer;

    // Task 2 completes at 19 on one core: within absolute deadline 20 -> MET.
    auto metWorkload = makeWorkload({
        makeTask(1, 0, 2, 20, 20, {{PhaseType::CPU, 11}}),
        makeTask(2, 5, 1, 15, 15, {{PhaseType::CPU, 8}}),
    });
    const auto metResult =
        makeEngine(metWorkload, std::make_unique<LowestTaskIdScheduler>(), 1).run();
    const auto metDeadlines = analyzer.analyze(metWorkload, metResult);
    ASSERT_EQ(metDeadlines.taskResults.size(), 2u);
    const auto& metTask2 = metDeadlines.taskResults[1];
    EXPECT_EQ(metTask2.taskId, 2);
    EXPECT_EQ(metTask2.deadline, 20);
    ASSERT_TRUE(metTask2.completionTime.has_value());
    EXPECT_EQ(*metTask2.completionTime, 19);
    EXPECT_TRUE(metTask2.metDeadline);
    EXPECT_TRUE(metDeadlines.allDeadlinesMet);

    // Same task with more CPU work misses on 1 core (completes 23 > 20) but
    // meets on 2 cores (completes 17 <= 20), judged against absolute 20.
    auto overloadWorkload = makeWorkload({
        makeTask(1, 0, 2, 20, 20, {{PhaseType::CPU, 11}}),
        makeTask(2, 5, 1, 15, 15, {{PhaseType::CPU, 12}}),
    });
    const auto single =
        makeEngine(overloadWorkload, std::make_unique<LowestTaskIdScheduler>(), 1).run();
    const auto singleDeadlines = analyzer.analyze(overloadWorkload, single);
    ASSERT_EQ(singleDeadlines.taskResults.size(), 2u);
    const auto& singleTask2 = singleDeadlines.taskResults[1];
    EXPECT_EQ(singleTask2.deadline, 20);
    ASSERT_TRUE(singleTask2.completionTime.has_value());
    EXPECT_EQ(*singleTask2.completionTime, 23);
    EXPECT_FALSE(singleTask2.metDeadline);
    EXPECT_FALSE(singleDeadlines.allDeadlinesMet);
    EXPECT_EQ(singleDeadlines.missedCount, 1u);

    const auto dual =
        makeEngine(overloadWorkload, std::make_unique<LowestTaskIdScheduler>(), 2).run();
    const auto dualDeadlines = analyzer.analyze(overloadWorkload, dual);
    ASSERT_EQ(dualDeadlines.taskResults.size(), 2u);
    const auto& dualTask2 = dualDeadlines.taskResults[1];
    EXPECT_EQ(dualTask2.deadline, 20);
    ASSERT_TRUE(dualTask2.completionTime.has_value());
    EXPECT_EQ(*dualTask2.completionTime, 17);
    EXPECT_TRUE(dualTask2.metDeadline);
    EXPECT_TRUE(dualDeadlines.allDeadlinesMet);
    EXPECT_EQ(dualDeadlines.missedCount, 0u);
}