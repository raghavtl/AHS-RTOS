#include <gtest/gtest.h>
#include <memory>

#include "src/core/Task.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/realtime/DeadlineAnalyzer.h"
#include "src/scheduler/EDFScheduler.h"
#include "src/scheduler/Scheduler.h"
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

ExecutionResult runWithLowestId(const Workload& workload) {
    ExecutionEngine engine(workload,
                           std::make_unique<LowestTaskIdScheduler>());
    return engine.run();
}

} // namespace

TEST(DeadlineAnalyzerTest, DeadlineMet) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 20, 20, {{PhaseType::CPU, 16}})});
    const auto result = runWithLowestId(workload);

    DeadlineAnalyzer analyzer;
    const auto overall = analyzer.analyze(workload, result);

    EXPECT_TRUE(overall.allDeadlinesMet);
    EXPECT_EQ(overall.missedCount, 0u);
    ASSERT_EQ(overall.taskResults.size(), 1u);
    EXPECT_EQ(overall.taskResults[0].taskId, 1);
    EXPECT_TRUE(overall.taskResults[0].completed);
    EXPECT_TRUE(overall.taskResults[0].metDeadline);
    ASSERT_TRUE(overall.taskResults[0].completionTime.has_value());
    EXPECT_EQ(*overall.taskResults[0].completionTime, 16);
    EXPECT_EQ(overall.taskResults[0].deadline, 20);
}

TEST(DeadlineAnalyzerTest, DeadlineExactlyMet) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 20, 20, {{PhaseType::CPU, 20}})});
    const auto result = runWithLowestId(workload);

    DeadlineAnalyzer analyzer;
    const auto overall = analyzer.analyze(workload, result);

    EXPECT_TRUE(overall.allDeadlinesMet);
    EXPECT_EQ(overall.missedCount, 0u);
    EXPECT_TRUE(overall.taskResults[0].metDeadline);
    ASSERT_TRUE(overall.taskResults[0].completionTime.has_value());
    EXPECT_EQ(*overall.taskResults[0].completionTime, 20);
}

TEST(DeadlineAnalyzerTest, DeadlineMissed) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 20, 20, {{PhaseType::CPU, 21}})});
    const auto result = runWithLowestId(workload);

    DeadlineAnalyzer analyzer;
    const auto overall = analyzer.analyze(workload, result);

    EXPECT_FALSE(overall.allDeadlinesMet);
    EXPECT_EQ(overall.missedCount, 1u);
    EXPECT_TRUE(overall.taskResults[0].completed);
    EXPECT_FALSE(overall.taskResults[0].metDeadline);
    ASSERT_TRUE(overall.taskResults[0].completionTime.has_value());
    EXPECT_EQ(*overall.taskResults[0].completionTime, 21);
}

TEST(DeadlineAnalyzerTest, MultipleTasksMixedOutcome) {
    auto workload = makeWorkload({
        makeTask(1, 0, 15, 15, {{PhaseType::CPU, 5}}),    // completes 5, MET
        makeTask(2, 0, 15, 15, {{PhaseType::CPU, 20}}),   // completes 25, MISSED
    });
    const auto result = runWithLowestId(workload);

    DeadlineAnalyzer analyzer;
    const auto overall = analyzer.analyze(workload, result);

    EXPECT_FALSE(overall.allDeadlinesMet);
    EXPECT_EQ(overall.missedCount, 1u);
    ASSERT_EQ(overall.taskResults.size(), 2u);
    EXPECT_TRUE(overall.taskResults[0].metDeadline);
    EXPECT_FALSE(overall.taskResults[1].metDeadline);
    EXPECT_EQ(overall.taskResults[1].taskId, 2);
}

TEST(DeadlineAnalyzerTest, AllDeadlinesMet) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 3}}),    // completes 3
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 4}}),    // completes 7
        makeTask(3, 0, 10, 10, {{PhaseType::CPU, 3}}),    // completes 10 (exact)
    });
    const auto result = runWithLowestId(workload);

    DeadlineAnalyzer analyzer;
    const auto overall = analyzer.analyze(workload, result);

    EXPECT_TRUE(overall.allDeadlinesMet);
    EXPECT_EQ(overall.missedCount, 0u);
    ASSERT_EQ(overall.taskResults.size(), 3u);
    for (const auto& taskResult : overall.taskResults) {
        EXPECT_TRUE(taskResult.metDeadline);
    }
}

TEST(DeadlineAnalyzerTest, IncompleteTaskIsMissed) {
    // Analyze a two-task workload against a result that only contains task 1.
    auto fullWorkload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 5}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 5}}),
    });
    auto partialWorkload = makeWorkload(
        {makeTask(1, 0, 10, 10, {{PhaseType::CPU, 5}})});
    const auto result = runWithLowestId(partialWorkload);

    DeadlineAnalyzer analyzer;
    const auto overall = analyzer.analyze(fullWorkload, result);

    EXPECT_FALSE(overall.allDeadlinesMet);
    EXPECT_EQ(overall.missedCount, 1u);
    ASSERT_EQ(overall.taskResults.size(), 2u);

    EXPECT_TRUE(overall.taskResults[0].metDeadline);
    EXPECT_TRUE(overall.taskResults[0].completed);

    EXPECT_FALSE(overall.taskResults[1].completed);
    EXPECT_FALSE(overall.taskResults[1].metDeadline);
    EXPECT_FALSE(overall.taskResults[1].completionTime.has_value());
    EXPECT_EQ(overall.taskResults[1].taskId, 2);
}

TEST(DeadlineAnalyzerTest, NonSequentialTaskIds) {
    auto workload = makeWorkload({
        makeTask(10, 0, 20, 20, {{PhaseType::CPU, 5}}),   // completes 12, MET
        makeTask(3, 0, 20, 20, {{PhaseType::CPU, 12}}),   // completes 12, MET
    });
    const auto result = runWithLowestId(workload);

    DeadlineAnalyzer analyzer;
    const auto overall = analyzer.analyze(workload, result);

    EXPECT_TRUE(overall.allDeadlinesMet);
    EXPECT_EQ(overall.missedCount, 0u);
    ASSERT_EQ(overall.taskResults.size(), 2u);
    EXPECT_EQ(overall.taskResults[0].taskId, 10);
    EXPECT_EQ(overall.taskResults[1].taskId, 3);
}

TEST(DeadlineAnalyzerTest, IoPhasesAffectCompletion) {
    // CPU4 + IO4 + CPU4 completes at 12; deadline 20 is met.
    auto metWorkload = makeWorkload(
        {makeTask(1, 0, 20, 20,
                  {{PhaseType::CPU, 4}, {PhaseType::IO, 4}, {PhaseType::CPU, 4}})});
    const auto metResult = runWithLowestId(metWorkload);

    DeadlineAnalyzer analyzer;
    const auto metOverall = analyzer.analyze(metWorkload, metResult);
    ASSERT_TRUE(metOverall.taskResults[0].completionTime.has_value());
    EXPECT_EQ(*metOverall.taskResults[0].completionTime, 12);
    EXPECT_TRUE(metOverall.allDeadlinesMet);

    // Same execution pattern with a tighter deadline of 8 is missed.
    auto missedWorkload = makeWorkload(
        {makeTask(1, 0, 8, 8,
                  {{PhaseType::CPU, 4}, {PhaseType::IO, 4}, {PhaseType::CPU, 4}})});
    const auto missedResult = runWithLowestId(missedWorkload);
    const auto missedOverall = analyzer.analyze(missedWorkload, missedResult);

    EXPECT_FALSE(missedOverall.allDeadlinesMet);
    EXPECT_EQ(missedOverall.missedCount, 1u);
    EXPECT_FALSE(missedOverall.taskResults[0].metDeadline);
}

TEST(DeadlineAnalyzerTest, AbsoluteDeadlineUsesArrival) {
    // Arrival 5 + deadline 15 => absolute deadline 20; task runs CPU 8
    // starting at 5, so it completes at 13, which is within the deadline.
    auto workload = makeWorkload(
        {makeTask(2, 5, 15, 15, {{PhaseType::CPU, 8}})});
    const auto result = runWithLowestId(workload);

    DeadlineAnalyzer analyzer;
    const auto overall = analyzer.analyze(workload, result);

    ASSERT_EQ(overall.taskResults.size(), 1u);
    EXPECT_EQ(overall.taskResults[0].deadline, 20);
    EXPECT_TRUE(overall.taskResults[0].metDeadline);
    ASSERT_TRUE(overall.taskResults[0].completionTime.has_value());
    EXPECT_EQ(*overall.taskResults[0].completionTime, 13);
    EXPECT_TRUE(overall.allDeadlinesMet);
}

TEST(DeadlineAnalyzerTest, OnlyPositiveRelativeDeadlinesAreAssessed) {
    Workload workload;
    workload.addTask(makeTask(1, 3, 0, 0, {{PhaseType::CPU, 2}}));
    workload.addTask(makeTask(2, 8, 2, 0, {{PhaseType::CPU, 2}}));

    const auto assessment = DeadlineAnalyzer{}.analyze(workload, runWithLowestId(workload));
    ASSERT_EQ(assessment.taskResults.size(), 1u);
    EXPECT_EQ(assessment.taskResults[0].taskId, 2);
    EXPECT_EQ(assessment.taskResults[0].deadline, 10);
    EXPECT_TRUE(assessment.taskResults[0].metDeadline);
    EXPECT_EQ(assessment.missedCount, 0u);
}

TEST(DeadlineAnalyzerTest, EmptyWorkload) {
    DeadlineAnalyzer analyzer;
    const auto overall = analyzer.analyze(Workload(), ExecutionResult());

    EXPECT_TRUE(overall.allDeadlinesMet);
    EXPECT_EQ(overall.missedCount, 0u);
    EXPECT_TRUE(overall.taskResults.empty());
}

TEST(DeadlineAnalyzerTest, DifferentCompletionOrdersReportedCorrectly) {
    // Both tasks need 6ms of CPU. T2 has the tighter deadline (10 vs 20).
    // A lowest-id scheduler completes T1 first; EDF completes T2 first. The
    // analyzer must judge each completion against the task's own deadline.
    auto workload = makeWorkload({
        makeTask(1, 0, 20, 20, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 6}}),
    });

    const auto lowestResult = runWithLowestId(workload);
    DeadlineAnalyzer analyzer;
    const auto lowestOverall = analyzer.analyze(workload, lowestResult);

    // T1 first (0-6, MET), then T2 (6-12, MISSED against deadline 10).
    EXPECT_EQ(*lowestOverall.taskResults[0].completionTime, 6);
    EXPECT_TRUE(lowestOverall.taskResults[0].metDeadline);
    EXPECT_EQ(*lowestOverall.taskResults[1].completionTime, 12);
    EXPECT_FALSE(lowestOverall.taskResults[1].metDeadline);
    EXPECT_FALSE(lowestOverall.allDeadlinesMet);
    EXPECT_EQ(lowestOverall.missedCount, 1u);

    ExecutionEngine edfEngine(workload, std::make_unique<EDFScheduler>());
    const auto edfResult = edfEngine.run();
    const auto edfOverall = analyzer.analyze(workload, edfResult);

    // T2 (deadline 10) first (0-6, MET), then T1 (6-12, MET against 20).
    EXPECT_EQ(*edfOverall.taskResults[0].completionTime, 12);
    EXPECT_TRUE(edfOverall.taskResults[0].metDeadline);
    EXPECT_EQ(*edfOverall.taskResults[1].completionTime, 6);
    EXPECT_TRUE(edfOverall.taskResults[1].metDeadline);
    EXPECT_TRUE(edfOverall.allDeadlinesMet);
    EXPECT_EQ(edfOverall.missedCount, 0u);
}

TEST(DeadlineAnalyzerTest, DeterministicRepeatedAnalysis) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 2}}),
    });
    const auto result = runWithLowestId(workload);

    DeadlineAnalyzer analyzer;
    const auto first = analyzer.analyze(workload, result);
    const auto second = analyzer.analyze(workload, result);

    EXPECT_EQ(first.allDeadlinesMet, second.allDeadlinesMet);
    EXPECT_EQ(first.missedCount, second.missedCount);
    ASSERT_EQ(first.taskResults.size(), second.taskResults.size());
    for (std::size_t i = 0; i < first.taskResults.size(); ++i) {
        EXPECT_EQ(first.taskResults[i].taskId, second.taskResults[i].taskId);
        EXPECT_EQ(first.taskResults[i].metDeadline,
                  second.taskResults[i].metDeadline);
    }
}
