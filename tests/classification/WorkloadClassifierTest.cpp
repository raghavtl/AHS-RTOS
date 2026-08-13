#include <gtest/gtest.h>

#include <cmath>
#include <initializer_list>
#include <utility>

#include "src/classification/WorkloadClassifier.h"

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

} // namespace

TEST(WorkloadClassifierTest, EmptyWorkload) {
    WorkloadClassifier classifier;
    const auto result = classifier.classify(Workload());

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.taskCount, 0u);
    EXPECT_EQ(result.type, WorkloadType::GENERAL);
    EXPECT_EQ(result.computeMix, ComputeMix::NONE);
    EXPECT_FALSE(result.realTimePresent);
    EXPECT_FALSE(result.periodicPresent);
    EXPECT_FALSE(result.hasUtilization);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.0);
    EXPECT_FALSE(result.cpuIoRatio.has_value());
    EXPECT_TRUE(result.tasks.empty());
}

TEST(WorkloadClassifierTest, CpuOnlyWorkload) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 6}}),
        makeTask(2, 0, 0, 0, 0, {{PhaseType::CPU, 4}}),
    });
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.type, WorkloadType::CPU_BOUND);
    EXPECT_EQ(result.computeMix, ComputeMix::CPU_BOUND);
    EXPECT_EQ(result.totalCpuExecution, 10LL);
    EXPECT_EQ(result.totalIoExecution, 0LL);
    EXPECT_FALSE(result.cpuIoRatio.has_value());
    EXPECT_FALSE(result.realTimePresent);
}

TEST(WorkloadClassifierTest, IoHeavyWorkload) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 8}}),
    });
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.type, WorkloadType::IO_BOUND);
    EXPECT_EQ(result.computeMix, ComputeMix::IO_BOUND);
    ASSERT_TRUE(result.cpuIoRatio.has_value());
    EXPECT_DOUBLE_EQ(*result.cpuIoRatio, 0.25);
}

TEST(WorkloadClassifierTest, MixedComputeWorkload) {
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 5}, {PhaseType::IO, 5}}),
    });
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.type, WorkloadType::MIXED);
    EXPECT_EQ(result.computeMix, ComputeMix::MIXED);
    ASSERT_TRUE(result.cpuIoRatio.has_value());
    EXPECT_DOUBLE_EQ(*result.cpuIoRatio, 1.0);
}

TEST(WorkloadClassifierTest, BoundaryRatioCpuBoundInclusive) {
    // Ratio exactly 2.0 hits the CPU-bound threshold (inclusive).
    auto workload = makeWorkload(
        {makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 4}, {PhaseType::IO, 2}})});
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.computeMix, ComputeMix::CPU_BOUND);
}

TEST(WorkloadClassifierTest, BoundaryRatioIoBoundInclusive) {
    // Ratio exactly 0.5 hits the I/O-bound threshold (inclusive).
    auto workload = makeWorkload(
        {makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 1}, {PhaseType::IO, 2}})});
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.computeMix, ComputeMix::IO_BOUND);
}

TEST(WorkloadClassifierTest, BetweenBoundariesIsMixed) {
    // Ratio 2/3 lies strictly between 0.5 and 2.0.
    auto workload = makeWorkload(
        {makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 3}})});
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.computeMix, ComputeMix::MIXED);
}

TEST(WorkloadClassifierTest, ZeroIoWithCpuNoDivisionByZero) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 5}})});
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.computeMix, ComputeMix::CPU_BOUND);
    EXPECT_FALSE(result.cpuIoRatio.has_value());
}

TEST(WorkloadClassifierTest, ZeroCpuWithIo) {
    auto workload = makeWorkload(
        {makeTask(1, 0, 0, 0, 0, {{PhaseType::IO, 5}})});
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.computeMix, ComputeMix::IO_BOUND);
    ASSERT_TRUE(result.cpuIoRatio.has_value());
    EXPECT_DOUBLE_EQ(*result.cpuIoRatio, 0.0);
}

TEST(WorkloadClassifierTest, MissingPhasesNoWork) {
    Task task(1, 0, 0, 0, 0, 0);
    Workload workload;
    workload.addTask(task);
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.computeMix, ComputeMix::NONE);
    EXPECT_EQ(result.type, WorkloadType::GENERAL);
}

TEST(WorkloadClassifierTest, RealTimeWorkloadNonPeriodic) {
    // Deadlines set, no periods: real-time but not periodic.
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 0, 2, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 20, 0, 1, {{PhaseType::CPU, 3}}),
    });
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.type, WorkloadType::REAL_TIME);
    EXPECT_TRUE(result.realTimePresent);
    EXPECT_TRUE(result.allRealTime);
    EXPECT_FALSE(result.periodicPresent);
    EXPECT_FALSE(result.allPeriodicRealTime);
}

TEST(WorkloadClassifierTest, PeriodicRealTimeWorkload) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 2, {{PhaseType::CPU, 3}}),
        makeTask(2, 0, 20, 20, 1, {{PhaseType::CPU, 3}}),
    });
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.type, WorkloadType::PERIODIC_REAL_TIME);
    EXPECT_TRUE(result.realTimePresent);
    EXPECT_TRUE(result.periodicPresent);
    EXPECT_TRUE(result.allPeriodicRealTime);
    EXPECT_EQ(result.tasks[0].nature, TaskNature::PERIODIC_REAL_TIME);
}

TEST(WorkloadClassifierTest, MixedRealtimeAndGeneralTypeMixed) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, 0, 0, 0, {{PhaseType::CPU, 4}}),
    });
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.type, WorkloadType::MIXED);
    EXPECT_TRUE(result.realTimePresent);
    EXPECT_FALSE(result.allRealTime);
}

TEST(WorkloadClassifierTest, TaskLevelClassificationPreservesDimensions) {
    // A task can be CPU-bound AND real-time; both dimensions are kept.
    auto workload = makeWorkload(
        {makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 8}, {PhaseType::IO, 1}})});
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    ASSERT_EQ(result.tasks.size(), 1u);
    const auto& task = result.tasks[0];
    EXPECT_EQ(task.computeMix, ComputeMix::CPU_BOUND);
    EXPECT_EQ(task.nature, TaskNature::PERIODIC_REAL_TIME);
    EXPECT_TRUE(task.hasDeadline);
    EXPECT_TRUE(task.hasPeriod);
    EXPECT_EQ(task.cpuExecution, 8LL);
    EXPECT_EQ(task.ioExecution, 1LL);
    EXPECT_EQ(task.cpuPhaseCount, 1u);
    EXPECT_EQ(task.ioPhaseCount, 1u);
}

TEST(WorkloadClassifierTest, UtilizationAggregated) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 4}}),   // 0.4
        makeTask(2, 0, 20, 20, 0, {{PhaseType::CPU, 2}}),   // 0.1
    });
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_TRUE(result.hasUtilization);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.5);
    EXPECT_TRUE(result.tasks[0].utilization.has_value());
    EXPECT_TRUE(result.tasks[1].utilization.has_value());
}

TEST(WorkloadClassifierTest, UtilizationIncompleteForNonPeriodic) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, 0, 0, 0, {{PhaseType::CPU, 4}}),
    });
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_FALSE(result.hasUtilization);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 0.0);
}

TEST(WorkloadClassifierTest, InvalidNegativePeriod) {
    Task task(1, 0, 0, 0, -10, 0);
    task.addPhase(PhaseType::CPU, 5);
    Workload workload;
    workload.addTask(task);

    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(WorkloadClassifierTest, InvalidNegativeDeadline) {
    Task task(1, 0, 0, -10, 10, 0);
    task.addPhase(PhaseType::CPU, 5);
    Workload workload;
    workload.addTask(task);

    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(WorkloadClassifierTest, InvalidNegativeWcet) {
    Task task(1, 0, 0, 0, 0, -5);
    task.addPhase(PhaseType::CPU, 5);
    Workload workload;
    workload.addTask(task);

    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(WorkloadClassifierTest, InvalidNegativePriority) {
    Task task(1, 0, -1, 0, 0, 0);
    task.addPhase(PhaseType::CPU, 5);
    Workload workload;
    workload.addTask(task);

    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_FALSE(result.reason.empty());
}

TEST(WorkloadClassifierTest, InvalidTaskIdentified) {
    Task invalid(2, 0, -1, 0, 0, 0);  // negative priority
    invalid.addPhase(PhaseType::CPU, 4);
    auto workload = makeWorkload({
        makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 4}}),
        invalid,
    });
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    EXPECT_FALSE(result.valid);
    EXPECT_NE(result.reason.find("task 2"), std::string::npos);
    EXPECT_NE(result.reason.find("is invalid"), std::string::npos);
}

TEST(WorkloadClassifierTest, ArbitraryTaskIdsCanonicalOrder) {
    auto workload = makeWorkload({
        makeTask(10, 0, 0, 0, 0, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, 0, 0, 0, {{PhaseType::CPU, 4}}),
        makeTask(7, 0, 0, 0, 0, {{PhaseType::CPU, 1}}),
    });
    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    ASSERT_EQ(result.tasks.size(), 3u);
    EXPECT_EQ(result.tasks[0].taskId, 3);
    EXPECT_EQ(result.tasks[1].taskId, 7);
    EXPECT_EQ(result.tasks[2].taskId, 10);
    EXPECT_EQ(result.totalCpuExecution, 7LL);
}

TEST(WorkloadClassifierTest, ShuffledOrderIndependence) {
    auto first = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 2}}),
        makeTask(2, 0, 20, 20, 0, {{PhaseType::CPU, 1}}),
        makeTask(3, 0, 30, 30, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 2}}),
    });
    auto shuffled = makeWorkload({
        makeTask(3, 0, 30, 30, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 2}}),
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 2}}),
        makeTask(2, 0, 20, 20, 0, {{PhaseType::CPU, 1}}),
    });

    WorkloadClassifier classifier;
    EXPECT_EQ(classifier.classify(first), classifier.classify(shuffled));
}

TEST(WorkloadClassifierTest, PrioritiesDetected) {
    auto distinct = makeWorkload({
        makeTask(1, 0, 0, 0, 3, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, 0, 0, 1, {{PhaseType::CPU, 2}}),
    });
    WorkloadClassifier classifier;
    const auto distinctResult = classifier.classify(distinct);

    ASSERT_TRUE(distinctResult.valid);
    EXPECT_TRUE(distinctResult.hasExplicitPriorities);
    EXPECT_TRUE(distinctResult.prioritiesDistinct);

    auto equal = makeWorkload({
        makeTask(1, 0, 0, 0, 2, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, 0, 0, 2, {{PhaseType::CPU, 2}}),
    });
    const auto equalResult = classifier.classify(equal);

    ASSERT_TRUE(equalResult.valid);
    EXPECT_TRUE(equalResult.hasExplicitPriorities);
    EXPECT_FALSE(equalResult.prioritiesDistinct);
}

TEST(WorkloadClassifierTest, CustomThresholdsConfigurable) {
    // Ratio 2.0: default thresholds classify CPU-bound; a stricter custom
    // CPU-bound threshold of 3.0 classifies it mixed.
    auto workload = makeWorkload(
        {makeTask(1, 0, 0, 0, 0, {{PhaseType::CPU, 8}, {PhaseType::IO, 4}})});

    WorkloadClassifier defaultClassifier;
    EXPECT_EQ(defaultClassifier.classify(workload).computeMix,
              ComputeMix::CPU_BOUND);

    WorkloadClassifier custom(3.0, 0.5);
    EXPECT_EQ(custom.classify(workload).computeMix, ComputeMix::MIXED);
}

TEST(WorkloadClassifierTest, InvalidThresholdConfigurationRejected) {
    EXPECT_THROW(WorkloadClassifier(1.0, 0.5), std::invalid_argument);
    EXPECT_THROW(WorkloadClassifier(2.0, 1.0), std::invalid_argument);
    EXPECT_THROW(WorkloadClassifier(0.5, 2.0), std::invalid_argument);
}

TEST(WorkloadClassifierTest, LargeValuesNoOverflow) {
    Workload workload;
    Task task(1, 0, 0, 2000000000, 2000000000, 0);
    // Sum of CPU phases exceeds the int range; long long summation is safe.
    for (int i = 0; i < 5; ++i) {
        task.addPhase(PhaseType::CPU, 500000000);
    }
    workload.addTask(task);

    WorkloadClassifier classifier;
    const auto result = classifier.classify(workload);

    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.totalCpuExecution, 2500000000LL);
    EXPECT_TRUE(result.hasUtilization);
    EXPECT_DOUBLE_EQ(result.totalUtilization, 1.25);
    EXPECT_EQ(result.type, WorkloadType::PERIODIC_REAL_TIME);
}

TEST(WorkloadClassifierTest, DeterministicRepeatedClassification) {
    auto workload = makeWorkload({
        makeTask(1, 0, 10, 10, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 2}}),
        makeTask(2, 0, 20, 20, 0, {{PhaseType::CPU, 1}}),
    });
    WorkloadClassifier classifier;

    const auto first = classifier.classify(workload);
    const auto second = classifier.classify(workload);

    EXPECT_EQ(first, second);
}
