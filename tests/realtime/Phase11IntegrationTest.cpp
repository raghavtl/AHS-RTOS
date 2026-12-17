#include <gtest/gtest.h>
#include <memory>

#include "src/core/Task.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/realtime/DeadlineAnalyzer.h"
#include "src/realtime/EDFAnalyzer.h"
#include "src/realtime/RMAnalyzer.h"
#include "src/realtime/SchedulabilityAnalyzer.h"
#include "src/scheduler/EDFScheduler.h"
#include "src/scheduler/RMScheduler.h"
#include "src/scheduler/Scheduler.h"
#include "src/workload/Workload.h"

// Phase 11 integration tests: probe the complete pipeline
//
//     task model -> workload -> RMS/EDF -> ExecutionEngine
//         -> ExecutionResult -> real-time analysis
//
// All expectations are exact and deterministic.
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

// Order in which the CPU is actually started across the whole trace;
// this is the deterministic execution order of the scheduler.
std::vector<int> cpuStartOrder(const ExecutionResult& result) {
    std::vector<int> order;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED && event.taskId.has_value()) {
            order.push_back(*event.taskId);
        }
    }
    return order;
}

} // namespace

TEST(Phase11IntegrationTest, EdFAndRmProduceDistinctDeterministicOrders) {
    // t1: deadline 20, period 50.  t2: deadline 100, period 15.
    // EDF runs t1 first (absolute deadline 20 < 100);
    // RM runs t2 first (period 15 < 50).
    auto workload = makeWorkload({
        makeTask(1, 0, 20, 50, {{PhaseType::CPU, 5}}),
        makeTask(2, 0, 100, 15, {{PhaseType::CPU, 5}}),
    });

    const auto edf = runWith(workload, std::make_unique<EDFScheduler>());
    EXPECT_EQ(cpuStartOrder(edf), (std::vector<int>{1, 2}));
    EXPECT_EQ(edf.completionTime(1), 5);
    EXPECT_EQ(edf.completionTime(2), 10);
    EXPECT_TRUE(edf.allCompleted());
    EXPECT_EQ(edf.totalTime(), 10);
    EXPECT_EQ(edf.cpuBusyTime(), 10);

    const auto rm = runWith(workload, std::make_unique<RMScheduler>());
    EXPECT_EQ(cpuStartOrder(rm), (std::vector<int>{2, 1}));
    EXPECT_EQ(rm.completionTime(2), 5);
    EXPECT_EQ(rm.completionTime(1), 10);
    EXPECT_TRUE(rm.allCompleted());
    EXPECT_EQ(rm.totalTime(), 10);
    EXPECT_EQ(rm.cpuBusyTime(), 10);

    // Neither single-CPU sufficient test (RM utilization bound, EDF U <= 1)
    // is proven for this non-implicit-deadline workload; the analyzers must
    // state exactly that instead of pretending a guarantee.
    SchedulabilityAnalyzer schedulability;
    EXPECT_EQ(schedulability.analyze(workload, RealtimePolicy::EDF).status,
              SchedulabilityStatus::NOT_PROVEN);
    EXPECT_EQ(
        schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC).status,
        SchedulabilityStatus::NOT_PROVEN);

    // The general worst-case response-time analysis remains decisive:
    //   t2 (period 15): any interference-free execution of 5 units
    //   t1 (period 50): 5 + 5 (one job of t2) = 10 within its deadline 20.
    RMAnalyzer rmAnalyzer;
    const auto rta = rmAnalyzer.analyzeResponseTimes(workload);
    ASSERT_TRUE(rta.valid);
    EXPECT_TRUE(rta.allSchedulable);
    ASSERT_EQ(rta.tasks.size(), 2u);
    EXPECT_EQ(rta.tasks[0].taskId, 2);
    EXPECT_EQ(rta.tasks[0].responseTime, 5);
    EXPECT_TRUE(rta.tasks[0].schedulable);
    EXPECT_EQ(rta.tasks[1].taskId, 1);
    EXPECT_EQ(rta.tasks[1].responseTime, 10);
    EXPECT_TRUE(rta.tasks[1].schedulable);

    DeadlineAnalyzer deadlineAnalyzer;
    const auto edfDeadlines = deadlineAnalyzer.analyze(workload, edf);
    EXPECT_TRUE(edfDeadlines.allDeadlinesMet);
    EXPECT_EQ(edfDeadlines.missedCount, 0u);
    const auto rmDeadlines = deadlineAnalyzer.analyze(workload, rm);
    EXPECT_TRUE(rmDeadlines.allDeadlinesMet);
    EXPECT_EQ(rmDeadlines.missedCount, 0u);
}

TEST(Phase11IntegrationTest, EdFStaggeredArrivalsUseAbsoluteDeadlines) {
    // Absolute deadlines: t1 = 0+30 = 30, t2 = 5+10 = 15, t3 = 2+20 = 22.
    // The two earlier deadlines trigger preemptions at ticks 2 and 5.
    // T2 finishes at 9, T3 resumes through 11, and T1 resumes through 15.
    auto workload = makeWorkload({
        makeTask(1, 0, 30, 30, {{PhaseType::CPU, 6}}),
        makeTask(2, 5, 10, 10, {{PhaseType::CPU, 4}}),
        makeTask(3, 2, 20, 20, {{PhaseType::CPU, 5}}),
    });

    const auto result = runWith(workload, std::make_unique<EDFScheduler>());
    EXPECT_EQ(cpuStartOrder(result), (std::vector<int>{1, 3, 2, 3, 1}));
    EXPECT_EQ(result.completionTime(1), 15);
    EXPECT_EQ(result.completionTime(2), 9);
    EXPECT_EQ(result.completionTime(3), 11);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 15);
    EXPECT_EQ(result.cpuBusyTime(), 15);

    // No CPU work before a task's arrival.
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED && event.taskId == 2) {
            EXPECT_GE(event.startTime, 5);
        }
        if (event.type == EventType::CPU_STARTED && event.taskId == 3) {
            EXPECT_GE(event.startTime, 2);
        }
    }

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0u);

    // Repeated execution with identical input produces an identical trace.
    const auto again = runWith(workload, std::make_unique<EDFScheduler>());
    ASSERT_EQ(result.trace().size(), again.trace().size());
    for (std::size_t i = 0; i < result.trace().size(); ++i) {
        EXPECT_EQ(result.trace()[i].taskId, again.trace()[i].taskId);
        EXPECT_EQ(result.trace()[i].type, again.trace()[i].type);
        EXPECT_EQ(result.trace()[i].startTime, again.trace()[i].startTime);
        EXPECT_EQ(result.trace()[i].endTime, again.trace()[i].endTime);
    }
}

TEST(Phase11IntegrationTest, EqualKeyTieBreakLowestStaticId) {
    // Equal absolute deadlines (10) and equal periods (10); both tasks
    // ready at t=0. The project tie convention (lowest ID) must decide,
    // regardless of the workload insertion order.
    auto workload = makeWorkload({
        makeTask(4, 0, 10, 10, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 2}}),
    });

    const auto edf = runWith(workload, std::make_unique<EDFScheduler>());
    EXPECT_EQ(cpuStartOrder(edf), (std::vector<int>{2, 4}));
    EXPECT_EQ(edf.completionTime(2), 2);
    EXPECT_EQ(edf.completionTime(4), 4);

    const auto rm = runWith(workload, std::make_unique<RMScheduler>());
    EXPECT_EQ(cpuStartOrder(rm), (std::vector<int>{2, 4}));
    EXPECT_EQ(rm.completionTime(2), 2);
    EXPECT_EQ(rm.completionTime(4), 4);

    DeadlineAnalyzer deadlineAnalyzer;
    EXPECT_TRUE(deadlineAnalyzer.analyze(workload, edf).allDeadlinesMet);
    EXPECT_TRUE(deadlineAnalyzer.analyze(workload, rm).allDeadlinesMet);
}

TEST(Phase11IntegrationTest, OverloadedEdFWorkloadMissesItsDeadline) {
    // U = 1.2 on one CPU: EDF analysis rejects the workload and the real
    // EDF execution misses the second task's deadline.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 6}}),
    });

    SchedulabilityAnalyzer schedulability;
    EXPECT_EQ(schedulability.analyze(workload, RealtimePolicy::EDF).status,
              SchedulabilityStatus::NOT_SCHEDULABLE);

    const auto result = runWith(workload, std::make_unique<EDFScheduler>());
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 12);
    EXPECT_EQ(cpuStartOrder(result), (std::vector<int>{1, 2}));

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_FALSE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 1u);
    EXPECT_TRUE(deadlines.taskResults[0].metDeadline);
    EXPECT_FALSE(deadlines.taskResults[1].metDeadline);
}

TEST(Phase11IntegrationTest, ManyTasksBothSchedulersStaySchedulable) {
    // Eight identical tasks, U = 0.8: both policies execute everything
    // within its deadline (total work 40 < deadline 50).
    Workload workload;
    for (int i = 1; i <= 8; ++i) {
        workload.addTask(makeTask(i, 0, 50, 50, {{PhaseType::CPU, 5}}));
    }

    SchedulabilityAnalyzer schedulability;
    EXPECT_EQ(schedulability.analyze(workload, RealtimePolicy::EDF).status,
              SchedulabilityStatus::SCHEDULABLE);

    const auto edf = runWith(workload, std::make_unique<EDFScheduler>());
    const auto rm = runWith(workload, std::make_unique<RMScheduler>());
    EXPECT_TRUE(edf.allCompleted());
    EXPECT_TRUE(rm.allCompleted());
    EXPECT_EQ(edf.totalTime(), 40);
    EXPECT_EQ(rm.totalTime(), 40);
    EXPECT_EQ(edf.cpuBusyTime(), 40);
    EXPECT_EQ(rm.cpuBusyTime(), 40);

    DeadlineAnalyzer deadlineAnalyzer;
    EXPECT_TRUE(deadlineAnalyzer.analyze(workload, edf).allDeadlinesMet);
    EXPECT_TRUE(deadlineAnalyzer.analyze(workload, rm).allDeadlinesMet);
}

TEST(Phase11IntegrationTest, TaskNeverRunsBeforeItsArrival) {
    // t2 has a short relative deadline (8) but arrives late; its absolute
    // deadline is 7+8 = 15. EDF must not run it before t=7, and both
    // schedulers complete it well inside its absolute deadline.
    auto workload = makeWorkload({
        makeTask(1, 0, 1000, 1000, {{PhaseType::CPU, 3}}),
        makeTask(2, 7, 8, 8, {{PhaseType::CPU, 3}}),
    });

    const auto runBoth = [&](std::unique_ptr<Scheduler> scheduler) {
        const auto result = runWith(workload, std::move(scheduler));
        EXPECT_EQ(cpuStartOrder(result), (std::vector<int>{1, 2}));
        EXPECT_EQ(result.completionTime(1), 3);
        EXPECT_TRUE(result.allCompleted());

        int start2 = -1;
        for (const auto& event : result.trace()) {
            if (event.type == EventType::CPU_STARTED && event.taskId == 2) {
                start2 = event.startTime;
            }
        }
        EXPECT_GE(start2, 7);

        DeadlineAnalyzer deadlineAnalyzer;
        const auto deadlines = deadlineAnalyzer.analyze(workload, result);
        EXPECT_TRUE(deadlines.allDeadlinesMet);
        EXPECT_EQ(deadlines.missedCount, 0u);
    };
    runBoth(std::make_unique<EDFScheduler>());
    runBoth(std::make_unique<RMScheduler>());
}

TEST(Phase11IntegrationTest, DeterministicAcrossCompleteRuns) {
    auto workload = makeWorkload({
        makeTask(1, 0, 20, 50, {{PhaseType::CPU, 5}}),
        makeTask(2, 0, 100, 15, {{PhaseType::CPU, 5}}),
        makeTask(3, 4, 30, 30, {{PhaseType::CPU, 3}}),
    });

    for (int pass = 0; pass < 2; ++pass) {
        const ExecutionResult first =
            runWith(workload, std::make_unique<EDFScheduler>());
        const ExecutionResult second =
            runWith(workload, std::make_unique<EDFScheduler>());
        const ExecutionResult rmFirst =
            runWith(workload, std::make_unique<RMScheduler>());
        const ExecutionResult rmSecond =
            runWith(workload, std::make_unique<RMScheduler>());
        ASSERT_EQ(first.trace().size(), second.trace().size());
        ASSERT_EQ(rmFirst.trace().size(), rmSecond.trace().size());
        for (std::size_t i = 0; i < first.trace().size(); ++i) {
            EXPECT_EQ(first.trace()[i].taskId, second.trace()[i].taskId);
            EXPECT_EQ(first.trace()[i].type, second.trace()[i].type);
            EXPECT_EQ(first.trace()[i].startTime, second.trace()[i].startTime);
            EXPECT_EQ(first.trace()[i].endTime, second.trace()[i].endTime);
        }
        for (std::size_t i = 0; i < rmFirst.trace().size(); ++i) {
            EXPECT_EQ(rmFirst.trace()[i].taskId, rmSecond.trace()[i].taskId);
            EXPECT_EQ(rmFirst.trace()[i].type, rmSecond.trace()[i].type);
            EXPECT_EQ(rmFirst.trace()[i].startTime, rmSecond.trace()[i].startTime);
            EXPECT_EQ(rmFirst.trace()[i].endTime, rmSecond.trace()[i].endTime);
        }
    }
}
