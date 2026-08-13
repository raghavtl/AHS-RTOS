#include <gtest/gtest.h>

#include "src/realtime/RealtimeTypes.h"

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

} // namespace

TEST(RealtimeTypesTest, CpuExecutionRequirementSumsCpuPhasesOnly) {
    auto task = makeTask(1, 0, 10, 10,
                         {{PhaseType::CPU, 3}, {PhaseType::IO, 2}, {PhaseType::CPU, 4}});
    EXPECT_EQ(cpuExecutionRequirement(task), 7);
}

TEST(RealtimeTypesTest, CpuExecutionRequirementConsecutiveCpuPhases) {
    auto task = makeTask(1, 0, 10, 10,
                         {{PhaseType::CPU, 2}, {PhaseType::CPU, 3}});
    EXPECT_EQ(cpuExecutionRequirement(task), 5);
}

TEST(RealtimeTypesTest, CpuExecutionRequirementIgnoresIo) {
    auto task = makeTask(1, 0, 10, 10, {{PhaseType::IO, 6}});
    EXPECT_EQ(cpuExecutionRequirement(task), 0);
}

TEST(RealtimeTypesTest, CpuExecutionRequirementNoPhases) {
    Task task(1, 0);
    EXPECT_EQ(cpuExecutionRequirement(task), 0);
}

TEST(RealtimeTypesTest, AbsoluteDeadlineAddsArrival) {
    auto task = makeTask(2, 5, 15, 15, {{PhaseType::CPU, 8}});
    EXPECT_EQ(absoluteDeadline(task), 20);
}

TEST(RealtimeTypesTest, AbsoluteDeadlineZeroArrival) {
    auto task = makeTask(1, 0, 10, 10, {{PhaseType::CPU, 5}});
    EXPECT_EQ(absoluteDeadline(task), 10);
}

TEST(RealtimeTypesTest, AbsoluteDeadlineNoOverflowOnLargeValues) {
    auto task = makeTask(1, 2000000000, 2000000000, 2000000000,
                         {{PhaseType::CPU, 5}});
    EXPECT_EQ(absoluteDeadline(task), 4000000000LL);
}

TEST(RealtimeTypesTest, CheckRealtimeTaskValid) {
    auto task = makeTask(1, 0, 10, 10, {{PhaseType::CPU, 5}});
    const auto check = checkRealtimeTask(task);
    EXPECT_TRUE(check.valid);
    EXPECT_TRUE(check.reason.empty());
}

TEST(RealtimeTypesTest, CheckRealtimeTaskZeroPeriod) {
    auto task = makeTask(1, 0, 10, 0, {{PhaseType::CPU, 5}});
    const auto check = checkRealtimeTask(task);
    EXPECT_FALSE(check.valid);
    EXPECT_FALSE(check.reason.empty());
}

TEST(RealtimeTypesTest, CheckRealtimeTaskZeroDeadline) {
    auto task = makeTask(1, 0, 0, 10, {{PhaseType::CPU, 5}});
    const auto check = checkRealtimeTask(task);
    EXPECT_FALSE(check.valid);
    EXPECT_FALSE(check.reason.empty());
}

TEST(RealtimeTypesTest, CheckRealtimeTaskNoCpuWork) {
    auto task = makeTask(1, 0, 10, 10, {{PhaseType::IO, 5}});
    const auto check = checkRealtimeTask(task);
    EXPECT_FALSE(check.valid);
    EXPECT_FALSE(check.reason.empty());
}

TEST(RealtimeTypesTest, TaskUtilizationCpuOverPeriod) {
    auto task = makeTask(1, 0, 10, 10,
                         {{PhaseType::CPU, 3}, {PhaseType::IO, 2}});
    EXPECT_DOUBLE_EQ(taskUtilization(task), 0.3);
}

TEST(RealtimeTypesTest, TaskUtilizationIgnoresIo) {
    auto task = makeTask(1, 0, 20, 20, {{PhaseType::IO, 6}});
    EXPECT_DOUBLE_EQ(taskUtilization(task), 0.0);
}

TEST(RealtimeTypesTest, TaskUtilizationFullCapacity) {
    auto task = makeTask(1, 0, 10, 10, {{PhaseType::CPU, 10}});
    EXPECT_DOUBLE_EQ(taskUtilization(task), 1.0);
}

TEST(RealtimeTypesTest, ImplicitDeadlineWhenEqual) {
    auto task = makeTask(1, 0, 10, 10, {{PhaseType::CPU, 5}});
    EXPECT_TRUE(hasImplicitDeadline(task));
}

TEST(RealtimeTypesTest, ConstrainedDeadlineNotImplicit) {
    auto task = makeTask(1, 0, 5, 10, {{PhaseType::CPU, 5}});
    EXPECT_FALSE(hasImplicitDeadline(task));
}

TEST(RealtimeTypesTest, ArbitraryDeadlineNotImplicit) {
    auto task = makeTask(1, 0, 15, 10, {{PhaseType::CPU, 5}});
    EXPECT_FALSE(hasImplicitDeadline(task));
}

TEST(RealtimeTypesTest, PolicyNames) {
    EXPECT_EQ(realtimePolicyName(RealtimePolicy::RATE_MONOTONIC), "RM");
    EXPECT_EQ(realtimePolicyName(RealtimePolicy::EDF), "EDF");
}

TEST(RealtimeTypesTest, AnalysisResultSchedulableHelper) {
    AnalysisResult schedulable;
    schedulable.valid = true;
    schedulable.status = SchedulabilityStatus::SCHEDULABLE;
    EXPECT_TRUE(schedulable.schedulable());

    AnalysisResult notSchedulable;
    notSchedulable.valid = true;
    notSchedulable.status = SchedulabilityStatus::NOT_SCHEDULABLE;
    EXPECT_FALSE(notSchedulable.schedulable());

    AnalysisResult notProven;
    notProven.valid = true;
    notProven.status = SchedulabilityStatus::NOT_PROVEN;
    EXPECT_FALSE(notProven.schedulable());

    AnalysisResult invalid;
    EXPECT_FALSE(invalid.schedulable());
}
