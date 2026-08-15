#include <gtest/gtest.h>
#include "src/core/Task.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/realtime/DeadlineAnalyzer.h"
#include "src/realtime/SchedulabilityAnalyzer.h"
#include "src/scheduler/HybridScheduler.h"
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

ExecutionResult runWithHybrid(const Workload& workload, std::size_t coreCount = 1) {
    HybridScheduler scheduler(workload, coreCount);
    ExecutionEngine engine(workload, std::make_unique<HybridScheduler>(workload, coreCount), coreCount);
    return engine.run();
}

} // namespace

TEST(HybridIntegrationTest, RealTimeWorkloadHybridExecution) {
    // Real-time workload with implicit deadlines where RM is proven
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, 30, 30, {{PhaseType::CPU, 2}}),
    });

    HybridScheduler scheduler(workload);
    EXPECT_TRUE(scheduler.isValid());
    EXPECT_EQ(scheduler.getDecision().selectedPolicy, HybridPolicy::RATE_MONOTONIC);

    const auto result = runWithHybrid(workload);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 6);

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0u);
}

TEST(HybridIntegrationTest, RealTimeWorkloadHybridSelectsEDF) {
    // Non-implicit deadline -> EDF selected
    auto workload = makeWorkload({
        makeTask(1, 0, 15, 10, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 25, 20, {{PhaseType::CPU, 2}}),
    });

    HybridScheduler scheduler(workload);
    EXPECT_TRUE(scheduler.isValid());
    EXPECT_EQ(scheduler.getDecision().selectedPolicy, HybridPolicy::EDF);

    const auto result = runWithHybrid(workload);
    EXPECT_TRUE(result.allCompleted());

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    // Both deadlines should be met for this schedulable workload
    EXPECT_TRUE(deadlines.allDeadlinesMet);
}

TEST(HybridIntegrationTest, NonRealTimeCPU_BoundHybridExecution) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, {{PhaseType::CPU, 10}}),
        makeTask(2, 0, 0, 0, {{PhaseType::CPU, 5}}),
        makeTask(3, 0, 0, 0, {{PhaseType::CPU, 3}}),
    });

    HybridScheduler scheduler(workload);
    EXPECT_TRUE(scheduler.isValid());
    EXPECT_EQ(scheduler.getDecision().selectedPolicy, HybridPolicy::FCFS);

    const auto result = runWithHybrid(workload);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 18);
}

TEST(HybridIntegrationTest, NonRealTimeIO_BoundHybridExecution) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 10}, {PhaseType::CPU, 2}}),
        makeTask(2, 0, 0, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 15}, {PhaseType::CPU, 3}}),
    });

    HybridScheduler scheduler(workload);
    EXPECT_TRUE(scheduler.isValid());
    EXPECT_EQ(scheduler.getDecision().selectedPolicy, HybridPolicy::SJF);

    const auto result = runWithHybrid(workload);
    EXPECT_TRUE(result.allCompleted());
}

TEST(HybridIntegrationTest, MixedWorkloadHybridExecution) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, {{PhaseType::CPU, 5}, {PhaseType::IO, 5}, {PhaseType::CPU, 3}}),
        makeTask(2, 0, 0, 0, {{PhaseType::CPU, 4}, {PhaseType::IO, 4}, {PhaseType::CPU, 2}}),
    });

    HybridScheduler scheduler(workload);
    EXPECT_TRUE(scheduler.isValid());
    EXPECT_EQ(scheduler.getDecision().selectedPolicy, HybridPolicy::ROUND_ROBIN);

    const auto result = runWithHybrid(workload);
    EXPECT_TRUE(result.allCompleted());
}

TEST(HybridIntegrationTest, MultiCoreHybridExecution) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(3, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(4, 0, 10, 10, {{PhaseType::CPU, 3}}),
    });

    HybridScheduler scheduler(workload, 4);
    EXPECT_TRUE(scheduler.isValid());
    std::cout << "Selected policy: " << static_cast<int>(scheduler.getDecision().selectedPolicy) << std::endl;

    const auto result = runWithHybrid(workload, 4);
    EXPECT_TRUE(result.allCompleted());
    std::cout << "Total time: " << result.totalTime() << std::endl;
    std::cout << "Core count: " << result.coreCount() << std::endl;
    std::cout << "Trace size: " << result.trace().size() << std::endl;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED && event.taskId.has_value()) {
            std::cout << "  CPU_STARTED: task=" << *event.taskId << " core=" << (event.coreId.has_value() ? std::to_string(*event.coreId) : "none") << " time=" << event.startTime << std::endl;
        }
    }

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
}

TEST(HybridIntegrationTest, HybridAdaptivePolicyReused) {
    // Verify that the hybrid scheduler actually uses the selected
    // existing scheduler by checking the execution pattern
    auto workload = makeWorkload({
        makeTask(1, 0, 20, 20, {{PhaseType::CPU, 5}}),  // Periodic, RM proven
        makeTask(2, 0, 30, 30, {{PhaseType::CPU, 3}}),
    });

    HybridScheduler scheduler(workload);
    EXPECT_TRUE(scheduler.isValid());
    EXPECT_EQ(scheduler.getDecision().selectedPolicy, HybridPolicy::RATE_MONOTONIC);

    const auto result = runWithHybrid(workload);
    EXPECT_TRUE(result.allCompleted());

    // Verify RM ordering: task 1 (period 20) before task 2 (period 30)
    // Both arrive at 0, so RM picks shorter period first
    EXPECT_EQ(result.completionTime(1), 5);
    EXPECT_EQ(result.completionTime(2), 8);

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
}

TEST(HybridIntegrationTest, HybridDeterministicMultiRun) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}}),
        makeTask(2, 2, 15, 15, {{PhaseType::CPU, 2}}),
        makeTask(3, 5, 20, 20, {{PhaseType::CPU, 3}}),
    });

    const auto run1 = runWithHybrid(workload);
    const auto run2 = runWithHybrid(workload);

    EXPECT_EQ(run1.totalTime(), run2.totalTime());
    EXPECT_EQ(run1.trace().size(), run2.trace().size());
    for (std::size_t i = 0; i < run1.trace().size(); ++i) {
        EXPECT_EQ(run1.trace()[i].taskId, run2.trace()[i].taskId);
        EXPECT_EQ(run1.trace()[i].type, run2.trace()[i].type);
        EXPECT_EQ(run1.trace()[i].startTime, run2.trace()[i].startTime);
        EXPECT_EQ(run1.trace()[i].endTime, run2.trace()[i].endTime);
    }
}

TEST(HybridIntegrationTest, OverloadedRealTimeHybridExecution) {
    // U = 1.2 > 1, EDF selected but not realTimeSafe
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 6}}),
    });

    HybridScheduler scheduler(workload);
    EXPECT_TRUE(scheduler.isValid());
    EXPECT_EQ(scheduler.getDecision().selectedPolicy, HybridPolicy::EDF);
    EXPECT_FALSE(scheduler.getDecision().realTimeSafe);

    const auto result = runWithHybrid(workload);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 12);

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_FALSE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 1u);
}

TEST(HybridIntegrationTest, SingleTaskHybridExecution) {
    auto workload = makeWorkload({
        makeTask(1, 0, 20, 20, {{PhaseType::CPU, 10}})
    });

    HybridScheduler scheduler(workload);
    EXPECT_TRUE(scheduler.isValid());
    // Single periodic task -> RM proven
    EXPECT_EQ(scheduler.getDecision().selectedPolicy, HybridPolicy::RATE_MONOTONIC);

    const auto result = runWithHybrid(workload);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.completionTime(1), 10);
    EXPECT_EQ(result.totalTime(), 10);
}

TEST(HybridIntegrationTest, HybridDecisionExplainabilityInOutput) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),
    });

    HybridScheduler scheduler(workload);
    const auto& decision = scheduler.getDecision();

    // Verify explainability fields
    EXPECT_FALSE(decision.reason.empty());
    EXPECT_GE(decision.factors.size(), 5);
    EXPECT_EQ(decision.selectedPolicy, HybridPolicy::RATE_MONOTONIC);
    EXPECT_TRUE(decision.realTimeSafe);

    // Run and verify completion
    const auto result = runWithHybrid(workload);
    EXPECT_TRUE(result.allCompleted());
}