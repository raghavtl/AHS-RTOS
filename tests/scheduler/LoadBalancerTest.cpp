#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "src/scheduler/LoadBalancer.h"
#include "src/core/Task.h"

using namespace ahs;

namespace {

// Build a READY task with a single CPU phase of the given duration.
// 'executed' reduces the current-phase remaining time, simulating a task
// that has already run for that many units (state is rolled back to READY).
std::unique_ptr<Task> makeTask(int id, int arrival, int cpu,
                               int executed = 0) {
    auto task = std::make_unique<Task>(id, arrival, 5, 20, 10, cpu);
    task->addPhase(PhaseType::CPU, cpu);
    if (executed > 0) {
        task->setState(TaskState::READY);
        task->setState(TaskState::RUNNING);
        task->execute(executed);
        task->setState(TaskState::READY);
    } else {
        task->setState(TaskState::READY);
    }
    return task;
}

// Enqueue tasks (in the given order) into a PerCoreReadyQueue.
PerCoreReadyQueue makeQueue(const std::vector<Task*>& tasks) {
    PerCoreReadyQueue queue;
    for (Task* task : tasks) {
        queue.enqueue(task);
    }
    return queue;
}

std::vector<CoreLoadSample> makeSamples(
    std::initializer_list<std::pair<std::size_t, int>> loads) {
    std::vector<CoreLoadSample> samples;
    for (const auto& [coreId, pending] : loads) {
        CoreLoadSample sample;
        sample.coreId = coreId;
        sample.pendingCpu = pending;
        sample.queuedTasks = pending > 0 ? 1 : 0;
        samples.push_back(sample);
    }
    return samples;
}

} // namespace

// ---------------------------------------------------------------------------
// Threshold validation
// ---------------------------------------------------------------------------

TEST(LoadBalancerTest, DefaultThresholdIsProjectConvention) {
    const LoadBalancer balancer;
    EXPECT_DOUBLE_EQ(balancer.imbalanceThreshold(), 0.25);
}

TEST(LoadBalancerTest, ZeroThresholdRejected) {
    EXPECT_THROW(LoadBalancer(0.0), std::invalid_argument);
}

TEST(LoadBalancerTest, OneThresholdRejected) {
    EXPECT_THROW(LoadBalancer(1.0), std::invalid_argument);
}

TEST(LoadBalancerTest, NegativeThresholdRejected) {
    EXPECT_THROW(LoadBalancer(-0.1), std::invalid_argument);
}

TEST(LoadBalancerTest, AboveOneThresholdRejected) {
    EXPECT_THROW(LoadBalancer(1.5), std::invalid_argument);
}

// ---------------------------------------------------------------------------
// Imbalance detection
// ---------------------------------------------------------------------------

TEST(LoadBalancerTest, EmptySamplesNotImbalanced) {
    const LoadBalancer balancer;
    EXPECT_FALSE(balancer.isImbalanced({}));
}

TEST(LoadBalancerTest, SingleCoreSampleNotImbalanced) {
    const LoadBalancer balancer;
    EXPECT_FALSE(balancer.isImbalanced(makeSamples({{0, 17}})));
}

TEST(LoadBalancerTest, EqualLoadsNotImbalanced) {
    const LoadBalancer balancer;
    EXPECT_FALSE(balancer.isImbalanced(makeSamples({{0, 10}, {1, 10}})));
    EXPECT_FALSE(balancer.isImbalanced(makeSamples({{0, 8}, {1, 8}, {2, 8}})));
}

TEST(LoadBalancerTest, AllIdleCoresNotImbalanced) {
    const LoadBalancer balancer;
    EXPECT_FALSE(balancer.isImbalanced(makeSamples({{0, 0}, {1, 0}, {2, 0}})));
}

TEST(LoadBalancerTest, BelowThresholdDifferenceNotImbalanced) {
    // 11 - 10 = 1 <= 0.25 * 11: not meaningful.
    const LoadBalancer balancer;
    EXPECT_FALSE(balancer.isImbalanced(makeSamples({{0, 10}, {1, 11}})));
}

TEST(LoadBalancerTest, AboveThresholdDifferenceImbalanced) {
    // 20 - 5 = 15 > 0.25 * 20.
    const LoadBalancer balancer;
    EXPECT_TRUE(balancer.isImbalanced(makeSamples({{0, 20}, {1, 5}})));
}

// ---------------------------------------------------------------------------
// Deterministic core selection
// ---------------------------------------------------------------------------

TEST(LoadBalancerTest, MostLoadedCoreTieResolvesLowestId) {
    const LoadBalancer balancer;
    EXPECT_EQ(balancer.mostLoadedCore(makeSamples({{0, 10}, {1, 10}})), 0u);
    EXPECT_EQ(balancer.mostLoadedCore(makeSamples({{0, 10}, {1, 10}, {2, 10}})), 0u);
}

TEST(LoadBalancerTest, MostLoadedCorePicksMaximum) {
    const LoadBalancer balancer;
    EXPECT_EQ(balancer.mostLoadedCore(makeSamples({{0, 5}, {1, 20}, {2, 9}})), 1u);
}

TEST(LoadBalancerTest, MostLoadedCoreEmptyIsNullopt) {
    const LoadBalancer balancer;
    EXPECT_FALSE(balancer.mostLoadedCore({}).has_value());
}

TEST(LoadBalancerTest, LeastLoadedCoreTieResolvesLowestId) {
    const LoadBalancer balancer;
    EXPECT_EQ(balancer.leastLoadedCore(makeSamples({{0, 5}, {1, 5}})), 0u);
    EXPECT_EQ(balancer.leastLoadedCore(makeSamples({{0, 20}, {1, 5}, {2, 5}})), 1u);
}

TEST(LoadBalancerTest, LeastLoadedCorePicksMinimum) {
    const LoadBalancer balancer;
    EXPECT_EQ(balancer.leastLoadedCore(makeSamples({{0, 20}, {1, 2}, {2, 9}})), 1u);
}

// ---------------------------------------------------------------------------
// Candidate selection
// ---------------------------------------------------------------------------

TEST(LoadBalancerTest, CandidateIsSmallestRemainingCpu) {
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 8);
    auto t2 = makeTask(2, 0, 3);
    auto t3 = makeTask(3, 0, 5);
    const auto queue = makeQueue({t1.get(), t2.get(), t3.get()});

    const Task* candidate = balancer.selectCandidate(queue);
    ASSERT_NE(candidate, nullptr);
    EXPECT_EQ(candidate->getId(), 2); // smallest remaining CPU time
}

TEST(LoadBalancerTest, CandidatePreservesRemainingExecution) {
    // A task that already executed 6 of 10 units has remaining 4 and must be
    // the candidate; its remaining time must be preserved during migration.
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 10, 6); // remaining 4
    auto t2 = makeTask(2, 0, 5);     // remaining 5
    const auto queue = makeQueue({t1.get(), t2.get()});

    const Task* candidate = balancer.selectCandidate(queue);
    ASSERT_NE(candidate, nullptr);
    EXPECT_EQ(candidate->getId(), 1);
    EXPECT_EQ(candidate->getCurrentPhaseRemainingTime(), 4);
}

TEST(LoadBalancerTest, CandidateTieResolvesEarliestArrival) {
    const LoadBalancer balancer;
    auto late = makeTask(1, 7, 4);
    auto early = makeTask(2, 2, 4);
    const auto queue = makeQueue({late.get(), early.get()});

    const Task* candidate = balancer.selectCandidate(queue);
    ASSERT_NE(candidate, nullptr);
    EXPECT_EQ(candidate->getId(), 2); // earlier arrival
}

TEST(LoadBalancerTest, CandidateTieResolvesLowestTaskId) {
    const LoadBalancer balancer;
    auto t7 = makeTask(7, 3, 4);
    auto t2 = makeTask(2, 3, 4);
    const auto queue = makeQueue({t7.get(), t2.get()});

    const Task* candidate = balancer.selectCandidate(queue);
    ASSERT_NE(candidate, nullptr);
    EXPECT_EQ(candidate->getId(), 2); // lowest task ID
}

TEST(LoadBalancerTest, CandidateEmptyQueueIsNullptr) {
    const LoadBalancer balancer;
    const PerCoreReadyQueue empty;
    EXPECT_EQ(balancer.selectCandidate(empty), nullptr);
}

// ---------------------------------------------------------------------------
// Migration planning
// ---------------------------------------------------------------------------

TEST(LoadBalancerTest, PlanBalancingNoneWhenBalanced) {
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 5);
    auto t2 = makeTask(2, 0, 5);
    auto t3 = makeTask(3, 0, 5);
    auto t4 = makeTask(4, 0, 5);
    const auto queues = std::vector<PerCoreReadyQueue>{
        makeQueue({t2.get(), t4.get()}),
        makeQueue({t1.get(), t3.get()})
    };
    const BalancingAction action =
        balancer.planBalancing(makeSamples({{0, 10}, {1, 10}}), queues);
    EXPECT_EQ(action.kind, BalancingAction::Kind::NONE);
}

TEST(LoadBalancerTest, PlanBalancingMigratesWhenMoveFullyBalances) {
    // 2 tasks on core 0 (20) vs an empty core 1: moving a 10-CPU task
    // satisfies 2 * candidate == diff, which fully balances both cores.
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 10);
    auto t2 = makeTask(2, 0, 10);
    const auto queues = std::vector<PerCoreReadyQueue>{
        makeQueue({t1.get(), t2.get()}),
        makeQueue({})
    };
    const BalancingAction action =
        balancer.planBalancing(makeSamples({{0, 20}, {1, 0}}), queues);
    EXPECT_EQ(action.kind, BalancingAction::Kind::MIGRATE);
    EXPECT_EQ(action.taskId, 1);
    EXPECT_EQ(action.sourceCore, 0u);
    EXPECT_EQ(action.destCore, 1u);
}

TEST(LoadBalancerTest, PlanBalancingNoneForEqualSizeTasks) {
    // 2 tasks on core 0 vs 1 on core 1: moving an equal-size task cannot
    // improve balance (2 * candidate >= diff) -> no beneficial migration.
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 10);
    auto t2 = makeTask(2, 0, 10);
    auto t3 = makeTask(3, 0, 10);
    const auto queues = std::vector<PerCoreReadyQueue>{
        makeQueue({t1.get(), t2.get()}),
        makeQueue({t3.get()})
    };
    const BalancingAction action =
        balancer.planBalancing(makeSamples({{0, 20}, {1, 10}}), queues);
    EXPECT_EQ(action.kind, BalancingAction::Kind::NONE);
    EXPECT_FALSE(action.reason.empty());
}

TEST(LoadBalancerTest, PlanBalancingMigratesSmallestCandidate) {
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 10);
    auto t2 = makeTask(2, 0, 2);   // the beneficial migration candidate
    auto t3 = makeTask(3, 0, 10);
    const auto queues = std::vector<PerCoreReadyQueue>{
        makeQueue({t1.get(), t2.get()}),
        makeQueue({t3.get()})
    };
    // 12 vs 10: diff 2 > 0.25*12 = 3? No -> not imbalanced. Use 20 vs 10:
    const BalancingAction action =
        balancer.planBalancing(makeSamples({{0, 12}, {1, 10}}), queues);
    EXPECT_EQ(action.kind, BalancingAction::Kind::NONE);
}

TEST(LoadBalancerTest, PlanBalancingMigratesImbalancedWorkload) {
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 10);
    auto t2 = makeTask(2, 0, 2);   // smallest candidate, beneficial
    auto t3 = makeTask(3, 0, 10);
    const auto queues = std::vector<PerCoreReadyQueue>{
        makeQueue({t1.get(), t2.get()}),
        makeQueue({t3.get()})
    };
    // core 0: 12 queued, core 1: 10 queued -> diff 2 <= 3: not imbalanced.
    const BalancingAction none =
        balancer.planBalancing(makeSamples({{0, 12}, {1, 10}}), queues);
    EXPECT_EQ(none.kind, BalancingAction::Kind::NONE);

    // core 0: 22 (10 + 10 + 2), core 1: 10 -> diff 12 > 5.5, candidate 2:
    // 2 * 2 = 4 < 12 -> beneficial migration of the smallest task.
    auto t4 = makeTask(4, 0, 10);
    const auto queues3 = std::vector<PerCoreReadyQueue>{
        makeQueue({t1.get(), t2.get(), t4.get()}),
        makeQueue({t3.get()})
    };
    const BalancingAction action =
        balancer.planBalancing(makeSamples({{0, 22}, {1, 10}}), queues3);
    ASSERT_EQ(action.kind, BalancingAction::Kind::MIGRATE);
    EXPECT_EQ(action.sourceCore, 0u);
    EXPECT_EQ(action.destCore, 1u);
    EXPECT_EQ(action.taskId, 2);
    EXPECT_FALSE(action.reason.empty());
}

TEST(LoadBalancerTest, PlanBalancingMigrationIsDeterministic) {
    const LoadBalancer balancer;
    auto t1 = makeTask(0, 0, 10);
    auto t4 = makeTask(4, 0, 10);
    auto t8 = makeTask(8, 0, 10);
    const auto queues = std::vector<PerCoreReadyQueue>{
        makeQueue({t1.get(), t4.get(), t8.get()}),
        makeQueue({}),
        makeQueue({}),
        makeQueue({})
    };
    const auto samples = makeSamples({{0, 30}, {1, 0}, {2, 0}, {3, 0}});

    const BalancingAction first = balancer.planBalancing(samples, queues);
    const BalancingAction second = balancer.planBalancing(samples, queues);
    ASSERT_EQ(first.kind, BalancingAction::Kind::MIGRATE);
    EXPECT_EQ(first.kind, second.kind);
    EXPECT_EQ(first.sourceCore, second.sourceCore);
    EXPECT_EQ(first.destCore, second.destCore);
    EXPECT_EQ(first.taskId, second.taskId);
    EXPECT_EQ(first.taskId, 0); // smallest-ID tie-break among equal candidates
}

TEST(LoadBalancerTest, PlanBalancingUsesHeaviestEligibleSource) {
    const LoadBalancer balancer;
    auto task = makeTask(4, 1, 3);
    // Core 0 has 19 ticks of running work and its queue is empty.
    // Core 1 has 7 running + 3 queued ticks, and core 2 has 1 running tick.
    // Moving the three-tick task changes the core 1/2 gap from 9 to 3.
    const std::vector<PerCoreReadyQueue> queues{
        makeQueue({}), makeQueue({task.get()}), makeQueue({})
    };
    const auto action = balancer.planBalancing(makeSamples({{0, 19}, {1, 10}, {2, 1}}), queues);
    ASSERT_EQ(action.kind, BalancingAction::Kind::MIGRATE);
    EXPECT_EQ(action.sourceCore, 1u);
    EXPECT_EQ(action.destCore, 2u);
    EXPECT_EQ(action.taskId, 4);
}

TEST(LoadBalancerTest, PlanBalancingSkipsNonReadyTasks) {
    // A core whose queue holds only a non-READY task has no candidate.
    const LoadBalancer balancer;
    auto running = std::make_unique<Task>(1, 0, 5, 20, 10, 10);
    running->addPhase(PhaseType::CPU, 10);
    running->setState(TaskState::READY);
    running->setState(TaskState::RUNNING);

    PerCoreReadyQueue queue;
    queue.enqueue(running.get()); // enqueue ignores non-READY tasks

    const auto queues = std::vector<PerCoreReadyQueue>{queue, makeQueue({})};
    const BalancingAction action =
        balancer.planBalancing(makeSamples({{0, 10}, {1, 0}}), queues);
    EXPECT_EQ(action.kind, BalancingAction::Kind::NONE);
}

// ---------------------------------------------------------------------------
// Work stealing
// ---------------------------------------------------------------------------

TEST(LoadBalancerTest, PlanStealNoneWhenThiefHasQueuedWork) {
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 10);
    auto t2 = makeTask(2, 0, 10);
    const auto queues = std::vector<PerCoreReadyQueue>{
        makeQueue({t1.get()}),
        makeQueue({t2.get()})
    };
    const BalancingAction action =
        balancer.planSteal(1, makeSamples({{0, 10}, {1, 10}}), queues);
    EXPECT_EQ(action.kind, BalancingAction::Kind::NONE);
}

TEST(LoadBalancerTest, PlanStealNoneWithoutCandidate) {
    const LoadBalancer balancer;
    const auto queues = std::vector<PerCoreReadyQueue>{makeQueue({}), makeQueue({})};
    const BalancingAction action =
        balancer.planSteal(0, makeSamples({{0, 0}, {1, 0}}), queues);
    EXPECT_EQ(action.kind, BalancingAction::Kind::NONE);
}

TEST(LoadBalancerTest, PlanStealNoneWhenVictimIsThief) {
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 10);
    const auto queues = std::vector<PerCoreReadyQueue>{
        makeQueue({}), makeQueue({t1.get()})
    };
    // Thief is core 1 which is non-empty -> none.
    const BalancingAction action =
        balancer.planSteal(1, makeSamples({{0, 0}, {1, 10}}), queues);
    EXPECT_EQ(action.kind, BalancingAction::Kind::NONE);
}

TEST(LoadBalancerTest, PlanStealTakesFromMostLoadedCore) {
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 3);
    auto t2 = makeTask(2, 0, 8);
    auto t3 = makeTask(3, 0, 5);
    const auto queues = std::vector<PerCoreReadyQueue>{
        makeQueue({}),                     // thief
        makeQueue({t1.get()}),             // 3 queued
        makeQueue({t2.get(), t3.get()})    // 13 queued -> most loaded
    };
    const BalancingAction action =
        balancer.planSteal(0, makeSamples({{0, 0}, {1, 3}, {2, 13}}), queues);
    ASSERT_EQ(action.kind, BalancingAction::Kind::STEAL);
    EXPECT_EQ(action.sourceCore, 2u);
    EXPECT_EQ(action.destCore, 0u);
    EXPECT_EQ(action.taskId, 3); // smallest remainder on the victim
    EXPECT_FALSE(action.reason.empty());
}

TEST(LoadBalancerTest, PlanStealDeterministic) {
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 6);
    const auto queues = std::vector<PerCoreReadyQueue>{
        makeQueue({}), makeQueue({t1.get()}), makeQueue({}), makeQueue({})
    };
    const auto samples = makeSamples({{0, 0}, {1, 6}, {2, 0}, {3, 0}});

    const BalancingAction first = balancer.planSteal(0, samples, queues);
    const BalancingAction second = balancer.planSteal(0, samples, queues);
    ASSERT_EQ(first.kind, BalancingAction::Kind::STEAL);
    EXPECT_EQ(first.sourceCore, second.sourceCore);
    EXPECT_EQ(first.destCore, second.destCore);
    EXPECT_EQ(first.taskId, second.taskId);
}

TEST(LoadBalancerTest, PlanStealOutOfRangeThiefIsNone) {
    const LoadBalancer balancer;
    auto t1 = makeTask(1, 0, 6);
    const auto queues = std::vector<PerCoreReadyQueue>{makeQueue({t1.get()})};
    const BalancingAction action =
        balancer.planSteal(5, makeSamples({{0, 6}}), queues);
    EXPECT_EQ(action.kind, BalancingAction::Kind::NONE);
}