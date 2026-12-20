#include <gtest/gtest.h>

#include <initializer_list>
#include <utility>

#include "src/adaptive/AdaptiveScheduler.h"
#include "src/classification/WorkloadClassifier.h"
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

// Runs the full Phase-8 chain for a workload: classify, analyze (EDF + RM),
// then recommend. All components are the real production implementations.
SchedulingRecommendation recommendFor(const Workload& workload,
                                      std::size_t cores = 1) {
    WorkloadClassifier classifier;
    const auto classification = classifier.classify(workload, cores);

    SchedulabilityAnalyzer schedulability;
    const auto edf =
        schedulability.analyze(workload, RealtimePolicy::EDF);
    const auto rm =
        schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC);

    AdaptiveScheduler adaptive;
    return adaptive.recommend(classification, edf, rm);
}

} // namespace

TEST(AdaptiveSchedulerTest, EmptyWorkloadNoRecommendation) {
    const auto recommendation = recommendFor(Workload());

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::NONE);
    EXPECT_FALSE(recommendation.reason.empty());
}

TEST(AdaptiveSchedulerTest, InvalidWorkloadNoRecommendation) {
    Task invalid(1, 0, 0, -10, 0, 0);  // negative period
    invalid.addPhase(PhaseType::CPU, 5);
    Workload workload;
    workload.addTask(invalid);

    const auto recommendation = recommendFor(workload);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::NONE);
    EXPECT_FALSE(recommendation.reason.empty());
}

TEST(AdaptiveSchedulerTest, CpuBoundRecommendFcfs) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 0, 0, 0, {{PhaseType::CPU, 4}}),
    });
    const auto recommendation = recommendFor(workload);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::FCFS);
    EXPECT_TRUE(recommendation.realTimeSafe);
    EXPECT_FALSE(recommendation.reason.empty());
}

TEST(AdaptiveSchedulerTest, IoBoundRecommendSjf) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 8}}),
        makeTask(2, 0, 0, 0, 0, {{PhaseType::CPU, 1}, {PhaseType::IO, 4}}),
    });
    const auto recommendation = recommendFor(workload);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::SJF);
    EXPECT_TRUE(recommendation.realTimeSafe);
}

TEST(AdaptiveSchedulerTest, MixedRecommendRoundRobin) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 5}, {PhaseType::IO, 5}}),
        makeTask(2, 0, 0, 0, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 3}}),
    });
    const auto recommendation = recommendFor(workload);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::ROUND_ROBIN);
    EXPECT_TRUE(recommendation.realTimeSafe);
}

TEST(AdaptiveSchedulerTest, GeneralWorkloadRecommendFcfs) {
    Task task1(1, 0, 0, 0, 0, 0);  // no phases, no deadlines
    Task task2(2, 0, 0, 0, 0, 0);
    Workload workload;
    workload.addTask(task1);
    workload.addTask(task2);

    const auto recommendation = recommendFor(workload);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::FCFS);
    EXPECT_TRUE(recommendation.realTimeSafe);
}

TEST(AdaptiveSchedulerTest, RealTimeSchedulableRecommendRm) {
    // U = 0.15 <= RM bound(2) ~= 0.828: RM is proven, and preferred over EDF.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 20, 20, 0, {{PhaseType::CPU, 1}}),
    });
    const auto recommendation = recommendFor(workload);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::RATE_MONOTONIC);
    EXPECT_TRUE(recommendation.realTimeSafe);
}

TEST(AdaptiveSchedulerTest, RealTimeEdfAppropriateRecommendEdf) {
    // U = 1.0 is above RM bound(2) ~= 0.828 but satisfies the exact EDF test.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 5}}),
        makeTask(2, 0, 10, 10, 0, {{PhaseType::CPU, 5}}),
    });
    const auto recommendation = recommendFor(workload);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::EDF);
    EXPECT_TRUE(recommendation.realTimeSafe);
}

TEST(AdaptiveSchedulerTest, SingleCoreBoundDoesNotGuaranteeMulticoreRun) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 20, 20, 0, {{PhaseType::CPU, 1}}),
    });
    const auto recommendation = recommendFor(workload, 2);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::RATE_MONOTONIC);
    EXPECT_FALSE(recommendation.realTimeSafe);
    EXPECT_NE(recommendation.reason.find("applies to one core"), std::string::npos);
}

TEST(AdaptiveSchedulerTest, RealTimeUnschedulableReported) {
    // U = 1.2 exceeds capacity: no policy is schedulable.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 10, 10, 0, {{PhaseType::CPU, 6}}),
    });
    const auto recommendation = recommendFor(workload);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::EDF);
    EXPECT_FALSE(recommendation.realTimeSafe);
    EXPECT_NE(recommendation.reason.find("NOT schedulable"),
              std::string::npos);
}

TEST(AdaptiveSchedulerTest, RealTimeInconclusiveReported) {
    // Constrained deadline (deadline < period): neither test is conclusive.
    auto workload = makeWorkload(
        {makeTask(1, 0, 8, 10, 0, {{PhaseType::CPU, 2}})});
    const auto recommendation = recommendFor(workload);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::EDF);
    EXPECT_FALSE(recommendation.realTimeSafe);
    EXPECT_NE(recommendation.reason.find("inconclusive"),
              std::string::npos);
}

TEST(AdaptiveSchedulerTest, DistinctPrioritiesRecommendPriority) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 3, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 0, 0, 1, {{PhaseType::CPU, 4}}),
    });
    const auto recommendation = recommendFor(workload);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::PRIORITY);
    EXPECT_TRUE(recommendation.realTimeSafe);
}

TEST(AdaptiveSchedulerTest, EqualPrioritiesNotPriority) {
    // All priorities equal: Priority offers no differentiation, so the
    // compute-mix rule applies (CPU-bound -> FCFS).
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 2, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 0, 0, 2, {{PhaseType::CPU, 4}}),
    });
    const auto recommendation = recommendFor(workload);

    EXPECT_EQ(recommendation.scheduler, RecommendedScheduler::FCFS);
    EXPECT_TRUE(recommendation.realTimeSafe);
}

TEST(AdaptiveSchedulerTest, TieCaseCpuBoundDeterministic) {
    // Two identical CPU-bound tasks: the FCFS choice is a tie case and must
    // be deterministic.
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 0, 0, 0, {{PhaseType::CPU, 4}}),
    });

    AdaptiveScheduler adaptive;
    WorkloadClassifier classifier;
    SchedulabilityAnalyzer schedulability;
    const auto classification = classifier.classify(workload);
    const auto edf = schedulability.analyze(workload, RealtimePolicy::EDF);
    const auto rm = schedulability.analyze(workload, RealtimePolicy::RATE_MONOTONIC);

    const auto first = adaptive.recommend(classification, edf, rm);
    const auto second = adaptive.recommend(classification, edf, rm);

    EXPECT_EQ(first.scheduler, RecommendedScheduler::FCFS);
    EXPECT_EQ(first.scheduler, second.scheduler);
    EXPECT_EQ(first.realTimeSafe, second.realTimeSafe);
    EXPECT_EQ(first.reason, second.reason);
}

TEST(AdaptiveSchedulerTest, TieCaseEqualPeriods) {
    // Two implicit-deadline tasks with equal periods: RM is proven, and the
    // choice is deterministic.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, 10, 10, 0, {{PhaseType::CPU, 2}}),
    });
    const auto first = recommendFor(workload);
    const auto second = recommendFor(workload);

    EXPECT_EQ(first.scheduler, RecommendedScheduler::RATE_MONOTONIC);
    EXPECT_EQ(first.scheduler, second.scheduler);
    EXPECT_EQ(first.reason, second.reason);
}

TEST(AdaptiveSchedulerTest, DeterministicRepeatedRecommendation) {
    auto workload = makeWorkload({
        makeTask(5, 2, 20, 20, 1, {{PhaseType::CPU, 3}, {PhaseType::IO, 2}}),
        makeTask(20, 0, 30, 30, 3, {{PhaseType::CPU, 2}}),
        makeTask(3, 1, 15, 15, 2, {{PhaseType::CPU, 1}, {PhaseType::IO, 1}}),
    });

    const auto first = recommendFor(workload);
    const auto second = recommendFor(workload);

    EXPECT_EQ(first.scheduler, second.scheduler);
    EXPECT_EQ(first.realTimeSafe, second.realTimeSafe);
    EXPECT_EQ(first.reason, second.reason);
    EXPECT_EQ(first.schedulerName(), second.schedulerName());
}

TEST(AdaptiveSchedulerTest, RecommendationNamesAndKeys) {
    EXPECT_EQ(SchedulingRecommendation{RecommendedScheduler::FCFS}.schedulerName(),
              "FCFS");
    EXPECT_EQ(SchedulingRecommendation{RecommendedScheduler::SJF}.schedulerName(),
              "SJF");
    EXPECT_EQ(SchedulingRecommendation{RecommendedScheduler::EDF}.schedulerName(),
              "EDF");
    EXPECT_EQ(SchedulingRecommendation{RecommendedScheduler::RATE_MONOTONIC}
                  .schedulerName(),
              "RM");
    EXPECT_EQ(SchedulingRecommendation{RecommendedScheduler::EDF}.schedulerKey(),
              "edf");
    EXPECT_EQ(SchedulingRecommendation{RecommendedScheduler::ROUND_ROBIN}
                  .schedulerKey(),
              "rr");
}
