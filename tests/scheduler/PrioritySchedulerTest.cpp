#include <gtest/gtest.h>
#include "src/core/Task.h"
#include "src/scheduler/PriorityScheduler.h"

using namespace ahs;

namespace {

Task makeTaskWithPriority(int id, int priority, int arrival = 0) {
    Task task(id, arrival);
    task.addPhase(PhaseType::CPU, 5);
    task.setPriority(priority);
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

TEST(PrioritySchedulerTest, Name) {
    PriorityScheduler s;
    EXPECT_EQ(s.name(), "Priority");
}

TEST(PrioritySchedulerTest, EmptySetReturnsNull) {
    PriorityScheduler s;
    EXPECT_EQ(s.selectNextTask({}), nullptr);
}

TEST(PrioritySchedulerTest, SingleReadyTask) {
    auto t = makeTaskWithPriority(1, 5);
    PriorityScheduler s;
    const Task* r = s.selectNextTask({&t});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(PrioritySchedulerTest, SelectsHighestPriority) {
    auto t1 = makeTaskWithPriority(1, 2);
    auto t2 = makeTaskWithPriority(2, 5);
    auto t3 = makeTaskWithPriority(3, 3);
    PriorityScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // priority=5 is highest
}

TEST(PrioritySchedulerTest, EqualPriorityTieBreaksEarliestArrival) {
    auto t1 = makeTaskWithPriority(1, 5, 10);
    auto t2 = makeTaskWithPriority(2, 5, 2);
    auto t3 = makeTaskWithPriority(3, 5, 5);
    PriorityScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // earliest arrival
}

TEST(PrioritySchedulerTest, EqualPriorityAndArrivalTieBreaksLowestId) {
    auto t1 = makeTaskWithPriority(5, 5, 0);
    auto t2 = makeTaskWithPriority(2, 5, 0);
    auto t3 = makeTaskWithPriority(8, 5, 0);
    PriorityScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}

TEST(PrioritySchedulerTest, IgnoresNonReadyTasks) {
    auto newT    = makeTaskInState(1, TaskState::NEW);
    auto running = makeTaskInState(2, TaskState::RUNNING);
    auto waiting = makeTaskInState(3, TaskState::WAITING_IO);
    auto ready   = makeTaskWithPriority(4, 1);
    PriorityScheduler s;
    const Task* r = s.selectNextTask({&newT, &running, &waiting, &ready});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 4);
}

TEST(PrioritySchedulerTest, IgnoresCompletedTasks) {
    auto c  = makeTaskInState(1, TaskState::COMPLETED);
    auto r2 = makeTaskWithPriority(2, 5);
    PriorityScheduler s;
    const Task* r = s.selectNextTask({&c, &r2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}

TEST(PrioritySchedulerTest, NullEntriesIgnored) {
    auto t = makeTaskWithPriority(3, 7);
    PriorityScheduler s;
    const Task* r = s.selectNextTask({nullptr, &t, nullptr});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);
}

TEST(PrioritySchedulerTest, Deterministic) {
    auto t1 = makeTaskWithPriority(1, 2);
    auto t2 = makeTaskWithPriority(2, 5);
    auto t3 = makeTaskWithPriority(3, 3);
    PriorityScheduler s;
    std::vector<const Task*> eligible = {&t1, &t2, &t3};
    for (int i = 0; i < 100; ++i) {
        const Task* r = s.selectNextTask(eligible);
        ASSERT_NE(r, nullptr);
        EXPECT_EQ(r->getId(), 2);
    }
}

TEST(PrioritySchedulerTest, DoesNotModifyTaskState) {
    auto a = makeTaskWithPriority(1, 5);
    auto b = makeTaskWithPriority(2, 3);
    TaskState beforeA = a.getState();
    TaskState beforeB = b.getState();
    PriorityScheduler s;
    (void)s.selectNextTask({&a, &b});
    EXPECT_EQ(a.getState(), beforeA);
    EXPECT_EQ(b.getState(), beforeB);
}

TEST(PrioritySchedulerTest, NonSequentialIds) {
    auto t10 = makeTaskWithPriority(10, 2);
    auto t3  = makeTaskWithPriority(3, 8);
    auto t7  = makeTaskWithPriority(7, 5);
    PriorityScheduler s;
    const Task* r = s.selectNextTask({&t10, &t3, &t7});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);  // priority=8
}

TEST(PrioritySchedulerTest, LowerNumericIsLowerPriority) {
    // Verify that priority=1 is NOT selected over priority=5.
    auto high = makeTaskWithPriority(1, 5);
    auto low  = makeTaskWithPriority(2, 1);
    PriorityScheduler s;
    const Task* r = s.selectNextTask({&high, &low});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);  // higher numeric = higher priority
}

TEST(PrioritySchedulerTest, LargeTaskSet) {
    std::vector<Task> tasks;
    for (int i = 0; i < 50; ++i) {
        tasks.push_back(makeTaskWithPriority(i + 1, i));
    }
    PriorityScheduler s;
    std::vector<const Task*> eligible;
    for (auto& t : tasks) eligible.push_back(&t);
    const Task* r = s.selectNextTask(eligible);
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 50);  // priority=49 (highest)
}
