#include <gtest/gtest.h>
#include <memory>
#include <string>

#include "src/scheduler/MultiCoreScheduler.h"
#include "src/scheduler/HybridScheduler.h"
#include "src/core/Task.h"
#include "src/workload/Workload.h"
#include "src/workload/WorkloadParser.h"
#include "src/realtime/RealtimeTypes.h"

using namespace ahs;

// Helper: create a simple workload with N tasks
static Workload createSimpleWorkload(std::size_t taskCount, int baseArrival = 0) {
    Workload workload;
    for (std::size_t i = 0; i < taskCount; ++i) {
        Task task(static_cast<int>(i), baseArrival + static_cast<int>(i),
                  5,  // priority
                  20, // deadline
                  10, // period
                  5); // WCET
        task.addPhase(PhaseType::CPU, 5);
        workload.addTask(std::move(task));
    }
    return workload;
}

// Helper: create a CPU-bound workload
static Workload createCpuBoundWorkload(std::size_t taskCount) {
    Workload workload;
    for (std::size_t i = 0; i < taskCount; ++i) {
        Task task(static_cast<int>(i), static_cast<int>(i),
                  5, 20, 10, 5);
        task.addPhase(PhaseType::CPU, 5);
        workload.addTask(std::move(task));
    }
    return workload;
}

// Helper: create an I/O-bound workload
static Workload createIOBoundWorkload(std::size_t taskCount) {
    Workload workload;
    for (std::size_t i = 0; i < taskCount; ++i) {
        Task task(static_cast<int>(i), static_cast<int>(i),
                  5, 20, 10, 5);
        task.addPhase(PhaseType::CPU, 2);
        task.addPhase(PhaseType::IO, 3);
        workload.addTask(std::move(task));
    }
    return workload;
}

TEST(MultiCoreSchedulerTest, EmptyWorkload) {
    Workload workload;
    EXPECT_THROW({
        MultiCoreScheduler scheduler(workload, 0);
    }, std::invalid_argument);
}

TEST(MultiCoreSchedulerTest, SingleCoreMode) {
    Workload workload = createSimpleWorkload(3);
    MultiCoreScheduler scheduler(workload, 1);
    EXPECT_TRUE(scheduler.isValid());
    EXPECT_EQ(scheduler.getProfile().coreCount, 1u);

    const auto& decision = scheduler.getDecision();
    EXPECT_NE(decision.selectedPolicy, HybridPolicy::NONE);
}

TEST(MultiCoreSchedulerTest, TwoCoreCpuBound) {
    Workload workload = createCpuBoundWorkload(4);
    MultiCoreScheduler scheduler(workload, 2);
    EXPECT_TRUE(scheduler.isValid());

    const auto& decision = scheduler.getDecision();
    EXPECT_NE(decision.selectedPolicy, HybridPolicy::NONE);

    const auto& corePolicies = scheduler.getCorePolicyMap();
    EXPECT_GE(corePolicies.size(), std::size_t(2));

    const auto& coreLoads = scheduler.getCoreLoads();
    EXPECT_GE(coreLoads.size(), std::size_t(2));
}

TEST(MultiCoreSchedulerTest, FourCoreMixedWorkload) {
    Workload workload = createIOBoundWorkload(8);
    MultiCoreScheduler scheduler(workload, 4);
    EXPECT_TRUE(scheduler.isValid());

    const auto& decision = scheduler.getDecision();
    EXPECT_NE(decision.selectedPolicy, HybridPolicy::NONE);

    const auto& corePolicies = scheduler.getCorePolicyMap();
    EXPECT_GE(corePolicies.size(), std::size_t(4));

    for (const auto& [coreId, policy] : corePolicies) {
        std::string justification = ::policyJustification(policy, scheduler.getProfile());
        EXPECT_FALSE(justification.empty());
    }
}

TEST(MultiCoreSchedulerTest, DeterministicDecision) {
    Workload workload = createCpuBoundWorkload(6);
    MultiCoreScheduler scheduler1(workload, 3);
    MultiCoreScheduler scheduler2(workload, 3);

    ASSERT_TRUE(scheduler1.isValid());
    ASSERT_TRUE(scheduler2.isValid());

    const auto& decision1 = scheduler1.getDecision();
    const auto& decision2 = scheduler2.getDecision();

    EXPECT_EQ(decision1.selectedPolicy, decision2.selectedPolicy);
    EXPECT_EQ(scheduler1.getCorePolicyMap(), scheduler2.getCorePolicyMap());
}

TEST(MultiCoreSchedulerTest, PolicyDistributionSensible) {
    Workload workload;
    for (int i = 0; i < 2; ++i) {
        Task task(i, i, 0, 10, 10, 3);
        task.addPhase(PhaseType::CPU, 3);
        workload.addTask(std::move(task));
    }
    for (int i = 2; i < 9; ++i) {
        Task task(i, i, 0, 0, 0, 5);
        task.addPhase(PhaseType::CPU, 5);
        workload.addTask(std::move(task));
    }

    MultiCoreScheduler scheduler(workload, 3);
    ASSERT_TRUE(scheduler.isValid());

    const auto& corePolicies = scheduler.getCorePolicyMap();
    int rmCount = 0, fcfsCount = 0, otherCount = 0;
    for (const auto& [coreId, policy] : corePolicies) {
        switch (policy) {
            case HybridPolicy::RATE_MONOTONIC: rmCount++; break;
            case HybridPolicy::FCFS:           fcfsCount++; break;
            default:                           otherCount++; break;
        }
    }

    int maxCount = std::max(rmCount, std::max(fcfsCount, otherCount));
    EXPECT_LT(maxCount, 3);
}

TEST(MultiCoreSchedulerTest, ValidProfileFields) {
    Workload workload = createCpuBoundWorkload(5);
    MultiCoreScheduler scheduler(workload, 2);
    ASSERT_TRUE(scheduler.isValid());

    const auto& profile = scheduler.getProfile();

    EXPECT_EQ(profile.coreCount, 2u);
    EXPECT_EQ(scheduler.getDecision().selectedPolicy, HybridPolicy::PER_CORE);
    EXPECT_GE(profile.perCoreTaskCount.size(), std::size_t(2));
    EXPECT_GE(profile.perCoreCpuExecution.size(), std::size_t(2));
    EXPECT_GE(profile.perCoreIoExecution.size(), std::size_t(2));
    EXPECT_GE(profile.perCorePolicy.size(), std::size_t(2));
    EXPECT_GE(profile.loadBalance, 0.0);
    EXPECT_LE(profile.loadBalance, 1.0);
}

TEST(MultiCoreSchedulerTest, SingleCoreFallsBackToHybridBehavior) {
    Workload workload = createSimpleWorkload(3, 0);

    HybridScheduler hybrid(workload, 1);
    MultiCoreScheduler multicore(workload, 1);

    ASSERT_TRUE(hybrid.isValid());
    ASSERT_TRUE(multicore.isValid());

    EXPECT_NE(hybrid.getDecision().selectedPolicy, HybridPolicy::NONE);
    EXPECT_NE(multicore.getDecision().selectedPolicy, HybridPolicy::NONE);

    EXPECT_EQ(hybrid.getProfile().taskCount, multicore.getProfile().taskCount);
    EXPECT_EQ(hybrid.getProfile().coreCount, multicore.getProfile().coreCount);
}
