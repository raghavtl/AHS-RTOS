#include <gtest/gtest.h>
#include "src/core/Task.h"
#include "src/scheduler/RoundRobinScheduler.h"

using namespace ahs;

namespace {

Task makeTaskWithBurst(int id, int burst, int arrival = 0) {
    Task task(id, arrival);
    task.addPhase(PhaseType::CPU, burst);
    task.setState(TaskState::READY);
    return task;
}

Task makeTaskInState(int id, TaskState state) {
    Task task(id, 0);
    task.addPhase(PhaseType::CPU, 5);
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
            task.execute(5);
            task.advancePhase();
            break;
        case TaskState::NEW:
        default:
            break;
    }
    return task;
}

} // namespace

TEST(RoundRobinSchedulerTest, Name) {
    RoundRobinScheduler s;
    EXPECT_EQ(s.name(), "RoundRobin");
}

TEST(RoundRobinSchedulerTest, DefaultQuantum) {
    RoundRobinScheduler s;
    EXPECT_EQ(s.getQuantum(), 2);
}

TEST(RoundRobinSchedulerTest, CustomQuantum) {
    RoundRobinScheduler s(5);
    EXPECT_EQ(s.getQuantum(), 5);
}

TEST(RoundRobinSchedulerTest, EmptySetReturnsNull) {
    RoundRobinScheduler s;
    EXPECT_EQ(s.selectNextTask({}), nullptr);
}

TEST(RoundRobinSchedulerTest, SingleReadyTask) {
    auto t = makeTaskWithBurst(1, 5);
    RoundRobinScheduler s;
    const Task* r = s.selectNextTask({&t});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(RoundRobinSchedulerTest, DispatchesInFifoOrder) {
    auto t1 = makeTaskWithBurst(1, 5, 0);
    auto t2 = makeTaskWithBurst(2, 5, 1);
    auto t3 = makeTaskWithBurst(3, 5, 2);
    RoundRobinScheduler s;

    // First call: all three eligible. FIFO by arrival.
    const Task* r1 = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r1, nullptr);
    EXPECT_EQ(r1->getId(), 1);

    // Dispatch t1, then call again (simulate t1 still running, not preempted yet)
    // Only t2 and t3 remain eligible.
    const Task* r2 = s.selectNextTask({&t2, &t3});
    ASSERT_NE(r2, nullptr);
    EXPECT_EQ(r2->getId(), 2);

    const Task* r3 = s.selectNextTask({&t3});
    ASSERT_NE(r3, nullptr);
    EXPECT_EQ(r3->getId(), 3);
}

TEST(RoundRobinSchedulerTest, PreemptionMovesTaskToBack) {
    auto t1 = makeTaskWithBurst(1, 5, 0);
    auto t2 = makeTaskWithBurst(2, 5, 0);
    auto t3 = makeTaskWithBurst(3, 5, 0);
    RoundRobinScheduler s;

    // Dispatch t1 (front of queue)
    const Task* r1 = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r1, nullptr);
    EXPECT_EQ(r1->getId(), 1);

    // Preempt t1 → goes to back
    s.onTaskPreempted(&t1);

    // Now queue is [t2, t3, t1]. Dispatch next.
    const Task* r2 = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r2, nullptr);
    EXPECT_EQ(r2->getId(), 2);

    // Preempt t2 → goes to back
    s.onTaskPreempted(&t2);

    // Queue is [t3, t1, t2]. Dispatch next.
    const Task* r3 = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r3, nullptr);
    EXPECT_EQ(r3->getId(), 3);

    // Queue is [t1, t2]. Dispatch next.
    const Task* r4 = s.selectNextTask({&t1, &t2});
    ASSERT_NE(r4, nullptr);
    EXPECT_EQ(r4->getId(), 1);
}

TEST(RoundRobinSchedulerTest, IgnoresNonReadyTasks) {
    auto newT    = makeTaskInState(1, TaskState::NEW);
    auto running = makeTaskInState(2, TaskState::RUNNING);
    auto waiting = makeTaskInState(3, TaskState::WAITING_IO);
    auto ready   = makeTaskWithBurst(4, 5);
    RoundRobinScheduler s;
    const Task* r = s.selectNextTask({&newT, &running, &waiting, &ready});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 4);
}

TEST(RoundRobinSchedulerTest, IgnoresCompletedTasks) {
    auto c  = makeTaskInState(1, TaskState::COMPLETED);
    auto r2 = makeTaskWithBurst(2, 5);
    RoundRobinScheduler s;
    const Task* r = s.selectNextTask({&c, &r2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}

TEST(RoundRobinSchedulerTest, NullEntriesIgnored) {
    auto t = makeTaskWithBurst(3, 5);
    RoundRobinScheduler s;
    const Task* r = s.selectNextTask({nullptr, &t, nullptr});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);
}

TEST(RoundRobinSchedulerTest, Deterministic) {
    auto t1 = makeTaskWithBurst(1, 5, 0);
    auto t2 = makeTaskWithBurst(2, 5, 0);
    RoundRobinScheduler s;
    for (int i = 0; i < 100; ++i) {
        const Task* r = s.selectNextTask({&t1, &t2});
        ASSERT_NE(r, nullptr);
        // Alternates: t1, t2, t1, t2, ...
        EXPECT_EQ(r->getId(), (i % 2 == 0) ? 1 : 2);
        s.onTaskPreempted(r);
    }
}

TEST(RoundRobinSchedulerTest, DoesNotModifyTaskState) {
    auto a = makeTaskWithBurst(1, 5);
    auto b = makeTaskWithBurst(2, 5);
    TaskState beforeA = a.getState();
    TaskState beforeB = b.getState();
    RoundRobinScheduler s;
    (void)s.selectNextTask({&a, &b});
    EXPECT_EQ(a.getState(), beforeA);
    EXPECT_EQ(b.getState(), beforeB);
}

TEST(RoundRobinSchedulerTest, NewTaskJoinsBack) {
    auto t1 = makeTaskWithBurst(1, 5, 0);
    auto t2 = makeTaskWithBurst(2, 5, 0);
    RoundRobinScheduler s;

    // Dispatch t1
    const Task* r1 = s.selectNextTask({&t1, &t2});
    ASSERT_NE(r1, nullptr);
    EXPECT_EQ(r1->getId(), 1);

    // t3 arrives — should go to back of queue
    auto t3 = makeTaskWithBurst(3, 5, 1);
    const Task* r2 = s.selectNextTask({&t2, &t3});
    ASSERT_NE(r2, nullptr);
    EXPECT_EQ(r2->getId(), 2);

    const Task* r3 = s.selectNextTask({&t3});
    ASSERT_NE(r3, nullptr);
    EXPECT_EQ(r3->getId(), 3);
}

TEST(RoundRobinSchedulerTest, NonSequentialIds) {
    auto t10 = makeTaskWithBurst(10, 5, 0);
    auto t3  = makeTaskWithBurst(3, 5, 0);
    auto t7  = makeTaskWithBurst(7, 5, 0);
    RoundRobinScheduler s;
    const Task* r = s.selectNextTask({&t10, &t3, &t7});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);  // first in sorted newcomer order
}

TEST(RoundRobinSchedulerTest, LargeTaskSet) {
    std::vector<Task> tasks;
    for (int i = 0; i < 50; ++i) {
        tasks.push_back(makeTaskWithBurst(i + 1, 5, i));
    }
    RoundRobinScheduler s;
    std::vector<const Task*> eligible;
    for (auto& t : tasks) eligible.push_back(&t);
    const Task* r = s.selectNextTask(eligible);
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);  // earliest arrival (arrival=0)
}
