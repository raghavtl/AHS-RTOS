#include <gtest/gtest.h>

#include "src/realtime/EDFAnalyzer.h"
#include "src/realtime/RMAnalyzer.h"
#include "src/realtime/SchedulabilityAnalyzer.h"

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

} // namespace

TEST(SchedulabilityAnalyzerTest, DispatchesToRM) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 1}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 1}}),
    });
    SchedulabilityAnalyzer analyzer;
    const auto result =
        analyzer.analyze(workload, RealtimePolicy::RATE_MONOTONIC);

    RMAnalyzer rm;
    const auto expected = rm.analyze(workload);

    EXPECT_EQ(result.status, expected.status);
    EXPECT_DOUBLE_EQ(result.utilization, expected.utilization);
    EXPECT_DOUBLE_EQ(result.bound, expected.bound);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
}

TEST(SchedulabilityAnalyzerTest, DispatchesToEDF) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 2}}),
    });
    SchedulabilityAnalyzer analyzer;
    const auto result = analyzer.analyze(workload, RealtimePolicy::EDF);

    EDFAnalyzer edf;
    const auto expected = edf.analyze(workload);

    EXPECT_EQ(result.status, expected.status);
    EXPECT_DOUBLE_EQ(result.utilization, expected.utilization);
    EXPECT_EQ(result.status, SchedulabilityStatus::SCHEDULABLE);
}

TEST(SchedulabilityAnalyzerTest, RmInconclusiveWhereEdfPasses) {
    // U = 0.9: above the 2-task RM bound (0.828...) but below capacity.
    // RM cannot prove schedulability; EDF can (implicit deadlines, U <= 1).
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 5}}),   // 0.5
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 4}}),   // 0.4
    });
    SchedulabilityAnalyzer analyzer;

    const auto rm = analyzer.analyze(workload, RealtimePolicy::RATE_MONOTONIC);
    const auto edf = analyzer.analyze(workload, RealtimePolicy::EDF);

    EXPECT_EQ(rm.status, SchedulabilityStatus::NOT_PROVEN);
    EXPECT_EQ(edf.status, SchedulabilityStatus::SCHEDULABLE);
}

TEST(SchedulabilityAnalyzerTest, BothRejectOverCapacity) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 10, 10, {{PhaseType::CPU, 6}}),
    });
    SchedulabilityAnalyzer analyzer;

    const auto rm = analyzer.analyze(workload, RealtimePolicy::RATE_MONOTONIC);
    const auto edf = analyzer.analyze(workload, RealtimePolicy::EDF);

    EXPECT_EQ(rm.status, SchedulabilityStatus::NOT_SCHEDULABLE);
    EXPECT_EQ(edf.status, SchedulabilityStatus::NOT_SCHEDULABLE);
}

TEST(SchedulabilityAnalyzerTest, EmptyWorkload) {
    SchedulabilityAnalyzer analyzer;

    const auto rm = analyzer.analyze(Workload(), RealtimePolicy::RATE_MONOTONIC);
    const auto edf = analyzer.analyze(Workload(), RealtimePolicy::EDF);

    EXPECT_TRUE(rm.valid);
    EXPECT_TRUE(edf.valid);
    EXPECT_EQ(rm.status, SchedulabilityStatus::SCHEDULABLE);
    EXPECT_EQ(edf.status, SchedulabilityStatus::SCHEDULABLE);
}

TEST(SchedulabilityAnalyzerTest, InvalidInput) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 0, {{PhaseType::CPU, 5}})});
    SchedulabilityAnalyzer analyzer;

    const auto rm = analyzer.analyze(workload, RealtimePolicy::RATE_MONOTONIC);
    const auto edf = analyzer.analyze(workload, RealtimePolicy::EDF);

    EXPECT_FALSE(rm.valid);
    EXPECT_FALSE(edf.valid);
    EXPECT_EQ(rm.status, SchedulabilityStatus::INVALID_INPUT);
    EXPECT_EQ(edf.status, SchedulabilityStatus::INVALID_INPUT);
}

TEST(SchedulabilityAnalyzerTest, DeterministicAcrossCalls) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 20, 20, {{PhaseType::CPU, 4}}),
    });
    SchedulabilityAnalyzer analyzer;

    const auto first = analyzer.analyze(workload, RealtimePolicy::EDF);
    const auto second = analyzer.analyze(workload, RealtimePolicy::EDF);

    EXPECT_EQ(first.status, second.status);
    EXPECT_DOUBLE_EQ(first.utilization, second.utilization);
}
