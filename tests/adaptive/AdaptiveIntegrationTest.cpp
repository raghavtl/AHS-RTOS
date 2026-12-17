#include <gtest/gtest.h>

#include <initializer_list>
#include <memory>
#include <utility>

#include "src/adaptive/AdaptiveScheduler.h"
#include "src/classification/WorkloadClassifier.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/realtime/DeadlineAnalyzer.h"
#include "src/realtime/SchedulabilityAnalyzer.h"

using namespace ahs;

namespace {

Task makeTask(int id,
              int arrival,
              int deadline,
              int period,
              int priority,
              std::initializer_list<std::pair<PhaseType, int>> phases) {
    Task task(id, arrival, priority, deadline, period, 0);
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

SchedulingRecommendation recommendFor(const Workload& workload) {
    WorkloadClassifier classifier;
    const auto classification = classifier.classify(workload);

    SchedulabilityAnalyzer schedulability;
    const auto edf = schedulability.analyze(workload, RealtimePolicy::EDF);
    const auto rm =
        schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC);

    AdaptiveScheduler adaptive;
    return adaptive.recommend(classification, edf, rm);
}

} // namespace

TEST(AdaptiveIntegrationTest, SchedulablePeriodicWorkloadEndToEnd) {
    // Periodic implicit-deadline workload, U <= RM bound: the chain must
    // recommend RM, the existing RM scheduler must meet every deadline.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 20, 20, 0, {{PhaseType::CPU, 1}}),
    });

    const auto recommendation = recommendFor(workload);
    ASSERT_EQ(recommendation.scheduler, RecommendedScheduler::RATE_MONOTONIC);
    ASSERT_TRUE(recommendation.realTimeSafe);

    auto scheduler = makeScheduler(recommendation.scheduler);
    ASSERT_NE(scheduler, nullptr);
    EXPECT_EQ(scheduler->name(), "RM");

    ExecutionEngine engine(workload, std::move(scheduler));
    const ExecutionResult result = engine.run();
    EXPECT_TRUE(result.allCompleted());

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0u);
}

TEST(AdaptiveIntegrationTest, EdfAppropriateWorkloadEndToEnd) {
    // U = 1.0 is above the RM bound but satisfies the exact EDF test: the
    // chain must recommend EDF and the existing EDF scheduler meets deadlines.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 5}}),
        makeTask(2, 0, 10, 10, 0, {{PhaseType::CPU, 5}}),
    });

    const auto recommendation = recommendFor(workload);
    ASSERT_EQ(recommendation.scheduler, RecommendedScheduler::EDF);
    ASSERT_TRUE(recommendation.realTimeSafe);

    auto scheduler = makeScheduler(recommendation.scheduler);
    ASSERT_NE(scheduler, nullptr);
    EXPECT_EQ(scheduler->name(), "EDF");

    ExecutionEngine engine(workload, std::move(scheduler));
    const ExecutionResult result = engine.run();
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 10);

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
    EXPECT_EQ(deadlines.missedCount, 0u);
}

TEST(AdaptiveIntegrationTest, CpuBoundWorkloadEndToEnd) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 0, 0, 0, {{PhaseType::CPU, 4}}),
    });

    const auto recommendation = recommendFor(workload);
    ASSERT_EQ(recommendation.scheduler, RecommendedScheduler::FCFS);

    auto scheduler = makeScheduler(recommendation.scheduler);
    ASSERT_NE(scheduler, nullptr);
    EXPECT_EQ(scheduler->name(), "FCFS");

    ExecutionEngine engine(workload, std::move(scheduler));
    const ExecutionResult result = engine.run();
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.cpuBusyTime(), 10);
}

TEST(AdaptiveIntegrationTest, IoBoundWorkloadEndToEnd) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 1}, {PhaseType::IO, 4}}),
        makeTask(2, 0, 0, 0, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 8}}),
    });

    const auto recommendation = recommendFor(workload);
    ASSERT_EQ(recommendation.scheduler, RecommendedScheduler::SJF);

    auto scheduler = makeScheduler(recommendation.scheduler);
    ASSERT_NE(scheduler, nullptr);

    ExecutionEngine engine(workload, std::move(scheduler));
    const ExecutionResult result = engine.run();
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.cpuBusyTime(), 3);
}

TEST(AdaptiveIntegrationTest, UnschedulableWorkloadReportsAndRuns) {
    // Over-capacity real-time workload: the chain must still return a concrete
    // recommendation (EDF) while explicitly NOT claiming deadline safety.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 10, 10, 0, {{PhaseType::CPU, 6}}),
    });

    const auto recommendation = recommendFor(workload);
    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::EDF);
    EXPECT_FALSE(recommendation.realTimeSafe);
    EXPECT_NE(recommendation.reason.find("NOT schedulable"),
              std::string::npos);

    // The recommended scheduler still executes (no crash), and the deadline
    // analysis reports the misses the schedulability analysis predicted.
    auto scheduler = makeScheduler(recommendation.scheduler);
    ASSERT_NE(scheduler, nullptr);
    ExecutionEngine engine(workload, std::move(scheduler));
    const ExecutionResult result = engine.run();
    EXPECT_TRUE(result.allCompleted());

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_FALSE(deadlines.allDeadlinesMet);
    EXPECT_GT(deadlines.missedCount, 0u);
}

TEST(AdaptiveIntegrationTest, NonSequentialIdsThroughPipeline) {
    auto workload = makeWorkload({
        makeTask(10, 0, 20, 20, 0, {{PhaseType::CPU, 2}}),
        makeTask(3, 1, 15, 15, 0, {{PhaseType::CPU, 2}}),
        makeTask(7, 0, 30, 30, 0, {{PhaseType::CPU, 1}}),
    });

    const auto recommendation = recommendFor(workload);
    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::RATE_MONOTONIC);

    auto scheduler = makeScheduler(recommendation.scheduler);
    ASSERT_NE(scheduler, nullptr);
    ExecutionEngine engine(workload, std::move(scheduler));
    const ExecutionResult result = engine.run();
    EXPECT_TRUE(result.allCompleted());

    DeadlineAnalyzer deadlineAnalyzer;
    const auto deadlines = deadlineAnalyzer.analyze(workload, result);
    EXPECT_TRUE(deadlines.allDeadlinesMet);
}

TEST(AdaptiveIntegrationTest, RecommendationAndExecutionDeterministic) {
    auto workload = makeWorkload({
        makeTask(5, 2, 20, 20, 1, {{PhaseType::CPU, 3}, {PhaseType::IO, 2}}),
        makeTask(20, 0, 30, 30, 3, {{PhaseType::CPU, 2}}),
        makeTask(3, 1, 15, 15, 2, {{PhaseType::CPU, 1}, {PhaseType::IO, 1}}),
    });

    const auto first = recommendFor(workload);
    const auto second = recommendFor(workload);
    EXPECT_EQ(first.scheduler, second.scheduler);
    EXPECT_EQ(first.reason, second.reason);

    auto scheduler1 = makeScheduler(first.scheduler);
    auto scheduler2 = makeScheduler(second.scheduler);
    ExecutionEngine engine1(workload, std::move(scheduler1));
    ExecutionEngine engine2(workload, std::move(scheduler2));
    EXPECT_EQ(engine1.run().totalTime(), engine2.run().totalTime());
}
