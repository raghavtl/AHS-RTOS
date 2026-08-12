#include <gtest/gtest.h>
#include "src/core/Task.h"
#include "src/scheduler/RMScheduler.h"

using namespace ahs;

namespace {

Task makeTaskWithPeriod(int id, int period, int arrival = 0) {
    Task task(id, arrival, 0, 0, period, 0);
    task.addPhase(PhaseType::CPU, 5);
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

TEST(RMSchedulerTest, Name) {
    RMScheduler s;
    EXPECT_EQ(s.name(), "RM");
}

TEST(RMSchedulerTest, EmptySetReturnsNull) {
    RMScheduler s;
    EXPECT_EQ(s.selectNextTask({}), nullptr);
}

TEST(RMSchedulerTest, SingleReadyTask) {
    auto t = makeTaskWithPeriod(1, 20);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(RMSchedulerTest, SelectsShortestPeriod) {
    auto t1 = makeTaskWithPeriod(1, 30);
    auto t2 = makeTaskWithPeriod(2, 10);
    auto t3 = makeTaskWithPeriod(3, 20);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // period=10 is shortest
}

TEST(RMSchedulerTest, EqualPeriodTieBreaksLowestId) {
    auto t1 = makeTaskWithPeriod(5, 20);
    auto t2 = makeTaskWithPeriod(2, 20);
    auto t3 = makeTaskWithPeriod(8, 20);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // lowest ID
}

TEST(RMSchedulerTest, IgnoresNonReadyTasks) {
    auto newT    = makeTaskInState(1, TaskState::NEW);
    auto running = makeTaskInState(2, TaskState::RUNNING);
    auto waiting = makeTaskInState(3, TaskState::WAITING_IO);
    auto ready   = makeTaskWithPeriod(4, 20);
    RMScheduler s;
    const Task* r = s.selectNextTask({&newT, &running, &waiting, &ready});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 4);
}

TEST(RMSchedulerTest, IgnoresCompletedTasks) {
    auto c  = makeTaskInState(1, TaskState::COMPLETED);
    auto r2 = makeTaskWithPeriod(2, 15);
    RMScheduler s;
    const Task* r = s.selectNextTask({&c, &r2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}

TEST(RMSchedulerTest, NullEntriesIgnored) {
    auto t = makeTaskWithPeriod(3, 25);
    RMScheduler s;
    const Task* r = s.selectNextTask({nullptr, &t, nullptr});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);
}

TEST(RMSchedulerTest, Deterministic) {
    auto t1 = makeTaskWithPeriod(1, 30);
    auto t2 = makeTaskWithPeriod(2, 10);
    auto t3 = makeTaskWithPeriod(3, 20);
    RMScheduler s;
    std::vector<const Task*> eligible = {&t1, &t2, &t3};
    for (int i = 0; i < 100; ++i) {
        const Task* r = s.selectNextTask(eligible);
        ASSERT_NE(r, nullptr);
        EXPECT_EQ(r->getId(), 2);
    }
}

TEST(RMSchedulerTest, DoesNotModifyTaskState) {
    auto a = makeTaskWithPeriod(1, 20);
    auto b = makeTaskWithPeriod(2, 10);
    TaskState beforeA = a.getState();
    TaskState beforeB = b.getState();
    RMScheduler s;
    (void)s.selectNextTask({&a, &b});
    EXPECT_EQ(a.getState(), beforeA);
    EXPECT_EQ(b.getState(), beforeB);
}

TEST(RMSchedulerTest, PeriodNotConfusedWithDeadline) {
    // Task with short deadline but long period should NOT be preferred
    // over a task with short period.
    Task t1(1, 0, 0, 5, 50, 0);   // deadline=5, period=50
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

TEST(RMSchedulerTest, NonSequentialIds) {
    auto t10 = makeTaskWithPeriod(10, 50);
    auto t3  = makeTaskWithPeriod(3, 10);
    auto t7  = makeTaskWithPeriod(7, 30);
    RMScheduler s;
    const Task* r = s.selectNextTask({&t10, &t3, &t7});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);  // period=10
}

TEST(RMSchedulerTest, LargeTaskSet) {
    std::vector<Task> tasks;
    for (int i = 0; i < 50; ++i) {
        tasks.push_back(makeTaskWithPeriod(i + 1, 100 - i));
    }
    RMScheduler s;
    std::vector<const Task*> eligible;
    for (auto& t : tasks) eligible.push_back(&t);
    const Task* r = s.selectNextTask(eligible);
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 50);  // period=50 (shortest)
}
