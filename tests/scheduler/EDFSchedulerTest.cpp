#include <gtest/gtest.h>
#include "src/core/Task.h"
#include "src/scheduler/EDFScheduler.h"

using namespace ahs;

namespace {

Task makeTaskWithDeadline(int id, int deadline, int arrival = 0) {
    Task task(id, arrival);
    task.addPhase(PhaseType::CPU, 5);
    task.setPriority(0);
    // We need to set deadline via constructor.
    // Task constructor: Task(id, arrival, priority=0, deadline=0, period=0, wcet=0)
    // Let's rebuild with correct params.
    return task;
}

Task makeTaskFull(int id, int arrival, int deadline, int period = 0) {
    Task task(id, arrival, 0, deadline, period, 0);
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

TEST(EDFSchedulerTest, Name) {
    EDFScheduler s;
    EXPECT_EQ(s.name(), "EDF");
}

TEST(EDFSchedulerTest, EmptySetReturnsNull) {
    EDFScheduler s;
    EXPECT_EQ(s.selectNextTask({}), nullptr);
}

TEST(EDFSchedulerTest, SingleReadyTask) {
    auto t = makeTaskFull(1, 0, 20);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(EDFSchedulerTest, SelectsEarliestDeadline) {
    auto t1 = makeTaskFull(1, 0, 30);
    auto t2 = makeTaskFull(2, 0, 10);
    auto t3 = makeTaskFull(3, 0, 20);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // deadline=10 is earliest
}

TEST(EDFSchedulerTest, EqualDeadlineTieBreaksLowestId) {
    auto t1 = makeTaskFull(5, 0, 20);
    auto t2 = makeTaskFull(2, 0, 20);
    auto t3 = makeTaskFull(8, 0, 20);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // lowest ID
}

TEST(EDFSchedulerTest, IgnoresNonReadyTasks) {
    auto newT    = makeTaskInState(1, TaskState::NEW);
    auto running = makeTaskInState(2, TaskState::RUNNING);
    auto waiting = makeTaskInState(3, TaskState::WAITING_IO);
    auto ready   = makeTaskFull(4, 0, 50);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&newT, &running, &waiting, &ready});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 4);
}

TEST(EDFSchedulerTest, IgnoresCompletedTasks) {
    auto c  = makeTaskInState(1, TaskState::COMPLETED);
    auto r2 = makeTaskFull(2, 0, 15);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&c, &r2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}

TEST(EDFSchedulerTest, NullEntriesIgnored) {
    auto t = makeTaskFull(3, 0, 25);
    EDFScheduler s;
    const Task* r = s.selectNextTask({nullptr, &t, nullptr});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);
}

TEST(EDFSchedulerTest, Deterministic) {
    auto t1 = makeTaskFull(1, 0, 30);
    auto t2 = makeTaskFull(2, 0, 10);
    auto t3 = makeTaskFull(3, 0, 20);
    EDFScheduler s;
    std::vector<const Task*> eligible = {&t1, &t2, &t3};
    for (int i = 0; i < 100; ++i) {
        const Task* r = s.selectNextTask(eligible);
        ASSERT_NE(r, nullptr);
        EXPECT_EQ(r->getId(), 2);
    }
}

TEST(EDFSchedulerTest, DoesNotModifyTaskState) {
    auto a = makeTaskFull(1, 0, 20);
    auto b = makeTaskFull(2, 0, 10);
    TaskState beforeA = a.getState();
    TaskState beforeB = b.getState();
    EDFScheduler s;
    (void)s.selectNextTask({&a, &b});
    EXPECT_EQ(a.getState(), beforeA);
    EXPECT_EQ(b.getState(), beforeB);
}

TEST(EDFSchedulerTest, DifferentArrivalTimes) {
    auto t1 = makeTaskFull(1, 0, 30);
    auto t2 = makeTaskFull(2, 5, 10);
    auto t3 = makeTaskFull(3, 2, 20);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // deadline=10 regardless of arrival
}

TEST(EDFSchedulerTest, NonSequentialIds) {
    auto t10 = makeTaskFull(10, 0, 50);
    auto t3  = makeTaskFull(3, 0, 10);
    auto t7  = makeTaskFull(7, 0, 30);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t10, &t3, &t7});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);  // deadline=10
}

TEST(EDFSchedulerTest, LargeTaskSet) {
    std::vector<Task> tasks;
    for (int i = 0; i < 50; ++i) {
        tasks.push_back(makeTaskFull(i + 1, 0, 100 - i));
    }
    EDFScheduler s;
    std::vector<const Task*> eligible;
    for (auto& t : tasks) eligible.push_back(&t);
    const Task* r = s.selectNextTask(eligible);
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 50);  // deadline=50 (earliest)
}
