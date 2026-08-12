#include <gtest/gtest.h>
#include "src/core/Task.h"
#include "src/scheduler/SJFScheduler.h"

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

TEST(SJFSchedulerTest, Name) {
    SJFScheduler s;
    EXPECT_EQ(s.name(), "SJF");
}

TEST(SJFSchedulerTest, EmptySetReturnsNull) {
    SJFScheduler s;
    EXPECT_EQ(s.selectNextTask({}), nullptr);
}

TEST(SJFSchedulerTest, SingleReadyTask) {
    auto t = makeTaskWithBurst(1, 5);
    SJFScheduler s;
    const Task* r = s.selectNextTask({&t});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(SJFSchedulerTest, SelectsShortestBurst) {
    auto t1 = makeTaskWithBurst(1, 8);
    auto t2 = makeTaskWithBurst(2, 3);
    auto t3 = makeTaskWithBurst(3, 5);
    SJFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // burst=3 is shortest
}

TEST(SJFSchedulerTest, EqualBurstTieBreaksEarliestArrival) {
    auto t1 = makeTaskWithBurst(1, 5, 10);
    auto t2 = makeTaskWithBurst(2, 5, 2);
    auto t3 = makeTaskWithBurst(3, 5, 5);
    SJFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // earliest arrival among equal bursts
}

TEST(SJFSchedulerTest, EqualBurstAndArrivalTieBreaksLowestId) {
    auto t1 = makeTaskWithBurst(5, 5, 0);
    auto t2 = makeTaskWithBurst(2, 5, 0);
    auto t3 = makeTaskWithBurst(8, 5, 0);
    SJFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}

TEST(SJFSchedulerTest, IgnoresNonReadyTasks) {
    auto newT    = makeTaskInState(1, TaskState::NEW);
    auto running = makeTaskInState(2, TaskState::RUNNING);
    auto waiting = makeTaskInState(3, TaskState::WAITING_IO);
    auto ready   = makeTaskWithBurst(4, 10);
    SJFScheduler s;
    const Task* r = s.selectNextTask({&newT, &running, &waiting, &ready});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 4);
}

TEST(SJFSchedulerTest, IgnoresCompletedTasks) {
    auto c  = makeTaskInState(1, TaskState::COMPLETED);
    auto r2 = makeTaskWithBurst(2, 3);
    SJFScheduler s;
    const Task* r = s.selectNextTask({&c, &r2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}

TEST(SJFSchedulerTest, NullEntriesIgnored) {
    auto t = makeTaskWithBurst(3, 7);
    SJFScheduler s;
    const Task* r = s.selectNextTask({nullptr, &t, nullptr});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);
}

TEST(SJFSchedulerTest, Deterministic) {
    auto t1 = makeTaskWithBurst(1, 8);
    auto t2 = makeTaskWithBurst(2, 3);
    auto t3 = makeTaskWithBurst(3, 5);
    SJFScheduler s;
    std::vector<const Task*> eligible = {&t1, &t2, &t3};
    for (int i = 0; i < 100; ++i) {
        const Task* r = s.selectNextTask(eligible);
        ASSERT_NE(r, nullptr);
        EXPECT_EQ(r->getId(), 2);
    }
}

TEST(SJFSchedulerTest, DoesNotModifyTaskState) {
    auto a = makeTaskWithBurst(1, 5);
    auto b = makeTaskWithBurst(2, 3);
    TaskState beforeA = a.getState();
    TaskState beforeB = b.getState();
    SJFScheduler s;
    (void)s.selectNextTask({&a, &b});
    EXPECT_EQ(a.getState(), beforeA);
    EXPECT_EQ(b.getState(), beforeB);
}

TEST(SJFSchedulerTest, NonSequentialIds) {
    auto t10 = makeTaskWithBurst(10, 8);
    auto t3  = makeTaskWithBurst(3, 3);
    auto t7  = makeTaskWithBurst(7, 5);
    SJFScheduler s;
    const Task* r = s.selectNextTask({&t10, &t3, &t7});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);
}

TEST(SJFSchedulerTest, LargeTaskSet) {
    std::vector<Task> tasks;
    for (int i = 0; i < 50; ++i) {
        tasks.push_back(makeTaskWithBurst(i + 1, 50 - i));
    }
    SJFScheduler s;
    std::vector<const Task*> eligible;
    for (auto& t : tasks) eligible.push_back(&t);
    const Task* r = s.selectNextTask(eligible);
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 50);  // burst=1 is shortest
}

TEST(SJFSchedulerTest, CpuIoTaskCurrentBurstUsed) {
    // Task with CPU(3), IO(2), CPU(10) — current burst is 3.
    Task t(1, 0);
    t.addPhase(PhaseType::CPU, 3);
    t.addPhase(PhaseType::IO, 2);
    t.addPhase(PhaseType::CPU, 10);
    t.setState(TaskState::READY);

    auto t2 = makeTaskWithBurst(2, 5);

    SJFScheduler s;
    const Task* r = s.selectNextTask({&t, &t2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);  // current burst=3 < 5
}
