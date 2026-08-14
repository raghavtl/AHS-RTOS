#include <gtest/gtest.h>
#include "src/core/Task.h"
#include "src/scheduler/RMScheduler.h"

// Phase 11: RMS (Rate Monotonic Scheduling) unit tests.
//
// The scheduler must select the READY task with the shortest period,
// resolving equal-period ties with the project convention:
// earliest arrival, then lowest task ID.
using namespace ahs;

namespace {

Task makeTask(int id, int arrival, int period) {
    Task task(id, arrival, 0, 0, period, 0);
    task.addPhase(PhaseType::CPU, 1);
    task.setState(TaskState::READY);
    return task;
}

Task makeTaskInState(int id, TaskState state) {
    Task task(id, 0);
    task.addPhase(PhaseType::CPU, 1);
    switch (state) {
        case TaskState::READY:
            task.setState(TaskState::READY);
            break;
        case TaskState::RUNNING:
            task.setState(TaskState::READY);
            task.setState(TaskState::RUNNING);
            break;
        case TaskState::WAITING_IO:
            task.setState(TaskState::READY);
            task.setState(TaskState::RUNNING);
            task.setState(TaskState::WAITING_IO);
            break;
        case TaskState::COMPLETED:
            task.setState(TaskState::READY);
            task.setState(TaskState::RUNNING);
            task.execute(1);
            task.advancePhase();
            break;
        case TaskState::NEW:
        default:
            break;
    }
    return task;
}

} // namespace

TEST(Phase11RMSchedulerTest, Name) {
    RMScheduler s;
    EXPECT_EQ(s.name(), "RM");
}

TEST(Phase11RMSchedulerTest, EmptySetReturnsNull) {
    RMScheduler s;
    EXPECT_EQ(s.selectNextTask({}), nullptr);
}

TEST(Phase11RMSchedulerTest, SingleReadyTask) {
    auto t = makeTask(1, 0, 20);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(Phase11RMSchedulerTest, SelectsShortestPeriod) {
    auto t1 = makeTask(1, 0, 30);
    auto t2 = makeTask(2, 0, 10);
    auto t3 = makeTask(3, 0, 20);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // period 10 is shortest
}

TEST(Phase11RMSchedulerTest, EqualPeriodSameArrivalTieBreaksLowestId) {
    auto t1 = makeTask(5, 0, 20);
    auto t2 = makeTask(2, 0, 20);
    auto t3 = makeTask(8, 0, 20);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // equal period, equal arrival -> lowest ID
}

TEST(Phase11RMSchedulerTest, EqualPeriodTieBreaksByEarliestArrival) {
    // Same period (10); arrival times differ. The earliest arrival holds
    // the highest fixed-priority rank in the tie.
    auto t1 = makeTask(1, 5, 10);
    auto t2 = makeTask(2, 0, 10);
    auto t3 = makeTask(3, 9, 10);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // earliest arrival (0)
}

TEST(Phase11RMSchedulerTest, EqualPeriodArrivalTieBreaksLowestId) {
    auto t1 = makeTask(1, 5, 10);
    auto t2 = makeTask(2, 5, 10);
    auto t3 = makeTask(3, 5, 10);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);  // equal period, equal arrival -> lowest ID
}

TEST(Phase11RMSchedulerTest, IgnoresNonReadyTasks) {
    auto newT    = makeTaskInState(1, TaskState::NEW);
    auto running = makeTaskInState(2, TaskState::RUNNING);
    auto waiting = makeTaskInState(3, TaskState::WAITING_IO);
    auto ready   = makeTask(4, 0, 50);
    RMScheduler s;
    const Task* r = s.selectNextTask({&newT, &running, &waiting, &ready});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 4);
}

TEST(Phase11RMSchedulerTest, IgnoresCompletedTasks) {
    auto c  = makeTaskInState(1, TaskState::COMPLETED);
    auto r2 = makeTask(2, 0, 15);
    RMScheduler s;
    const Task* r = s.selectNextTask({&c, &r2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}

TEST(Phase11RMSchedulerTest, NullEntriesIgnored) {
    auto t = makeTask(3, 0, 25);
    RMScheduler s;
    const Task* r = s.selectNextTask({nullptr, &t, nullptr});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);
}

TEST(Phase11RMSchedulerTest, DeterministicRepeatedSelection) {
    auto t1 = makeTask(1, 0, 30);
    auto t2 = makeTask(2, 0, 10);
    auto t3 = makeTask(3, 0, 20);
    RMScheduler s;
    std::vector<const Task*> eligible = {&t1, &t2, &t3};
    for (int i = 0; i < 100; ++i) {
        const Task* r = s.selectNextTask(eligible);
        ASSERT_NE(r, nullptr);
        EXPECT_EQ(r->getId(), 2);
    }
}

TEST(Phase11RMSchedulerTest, SelectionIndependentOfVectorOrder) {
    auto t1 = makeTask(1, 0, 30);
    auto t2 = makeTask(2, 0, 10);
    auto t3 = makeTask(3, 0, 20);
    RMScheduler s;
    const Task* a = s.selectNextTask({&t1, &t2, &t3});
    const Task* b = s.selectNextTask({&t3, &t1, &t2});
    const Task* c = s.selectNextTask({&t2, &t3, &t1});
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    ASSERT_NE(c, nullptr);
    EXPECT_EQ(a->getId(), b->getId());
    EXPECT_EQ(b->getId(), c->getId());
}

TEST(Phase11RMSchedulerTest, DoesNotModifyTaskState) {
    auto a = makeTask(1, 0, 20);
    auto b = makeTask(2, 3, 10);
    const TaskState beforeA = a.getState();
    const TaskState beforeB = b.getState();
    RMScheduler s;
    (void)s.selectNextTask({&a, &b});
    EXPECT_EQ(a.getState(), beforeA);
    EXPECT_EQ(b.getState(), beforeB);
}

TEST(Phase11RMSchedulerTest, PeriodNotConfusedWithDeadline) {
    // A task with a short deadline but a long period is NOT preferred;
    // priority comes from the period alone.
    Task t1(1, 0, 0, 5, 50, 0);    // deadline=5,  period=50
    t1.addPhase(PhaseType::CPU, 5);
    t1.setState(TaskState::READY);

    Task t2(2, 0, 0, 100, 10, 0);  // deadline=100, period=10
    t2.addPhase(PhaseType::CPU, 5);
    t2.setState(TaskState::READY);

    RMScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // shorter period wins, not shorter deadline
}

TEST(Phase11RMSchedulerTest, NonSequentialIds) {
    auto t10 = makeTask(10, 0, 50);
    auto t3  = makeTask(3, 0, 10);
    auto t7  = makeTask(7, 0, 30);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t10, &t3, &t7});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);  // period 10
}

TEST(Phase11RMSchedulerTest, LargeTaskSet) {
    std::vector<Task> tasks;
    for (int i = 0; i < 50; ++i) {
        tasks.push_back(makeTask(i + 1, 0, 100 - i));
    }
    RMScheduler s;
    std::vector<const Task*> eligible;
    for (auto& t : tasks) {
        eligible.push_back(&t);
    }
    const Task* r = s.selectNextTask(eligible);
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 50);  // period 50 is shortest
}

TEST(Phase11RMSchedulerTest, ZeroPeriodDefensive) {
    // A direct-constructed task with period 0 ranks above any positive
    // period; selection must remain deterministic.
    auto t1 = makeTask(1, 0, 0);
    auto t2 = makeTask(2, 0, 5);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(Phase11RMSchedulerTest, NegativePeriodDefensive) {
    // Defensive ordering for a direct-constructed task with a negative
    // period: smaller period still ranks higher, deterministically.
    auto t1 = makeTask(1, 0, -5);
    auto t2 = makeTask(2, 0, 10);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(Phase11RMSchedulerTest, ExtremePeriodsNoOverflow) {
    // Large period values require only comparisons, never sums, so the
    // selection stays exact and deterministic at extreme magnitudes.
    auto t1 = makeTask(1, 0, 2000000000);
    auto t2 = makeTask(2, 0, 1000000000);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}