#include <gtest/gtest.h>
#include "src/core/Task.h"
#include "src/scheduler/Scheduler.h"

using namespace ahs;

namespace {

const Task* selectFrom(const Scheduler& scheduler, std::vector<const Task*> tasks) {
    return scheduler.selectNextTask(tasks);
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

TEST(SchedulerTest, BaselineName) {
    LowestTaskIdScheduler scheduler;
    EXPECT_EQ(scheduler.name(), "LowestTaskId");
}

TEST(SchedulerTest, EmptyReadySetReturnsNull) {
    LowestTaskIdScheduler scheduler;
    std::vector<const Task*> empty;
    EXPECT_EQ(scheduler.selectNextTask(empty), nullptr);
}

TEST(SchedulerTest, SingleReadyTaskSelected) {
    auto task = makeTaskInState(7, TaskState::READY);
    LowestTaskIdScheduler scheduler;
    const Task* selected = scheduler.selectNextTask({&task});
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->getId(), 7);
}

TEST(SchedulerTest, MultipleReadyTasksSelectLowestId) {
    auto a = makeTaskInState(10, TaskState::READY);
    auto b = makeTaskInState(3, TaskState::READY);
    auto c = makeTaskInState(7, TaskState::READY);

    LowestTaskIdScheduler scheduler;
    const Task* selected = scheduler.selectNextTask({&a, &b, &c});
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->getId(), 3);
}

TEST(SchedulerTest, SelectionIndependentOfInputOrder) {
    auto a = makeTaskInState(10, TaskState::READY);
    auto b = makeTaskInState(3, TaskState::READY);
    auto c = makeTaskInState(7, TaskState::READY);

    LowestTaskIdScheduler scheduler;
    EXPECT_EQ(scheduler.selectNextTask({&a, &b, &c})->getId(), 3);
    EXPECT_EQ(scheduler.selectNextTask({&c, &a, &b})->getId(), 3);
    EXPECT_EQ(scheduler.selectNextTask({&b, &c, &a})->getId(), 3);
}

TEST(SchedulerTest, NonReadyTasksAreIgnored) {
    auto newTask = makeTaskInState(1, TaskState::NEW);
    auto running = makeTaskInState(2, TaskState::RUNNING);
    auto waiting = makeTaskInState(3, TaskState::WAITING_IO);
    auto readyTask = makeTaskInState(4, TaskState::READY);

    LowestTaskIdScheduler scheduler;
    const Task* selected = scheduler.selectNextTask({&newTask, &running, &waiting, &readyTask});
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->getId(), 4);
}

TEST(SchedulerTest, CompletedTaskIsIgnored) {
    auto completed = makeTaskInState(1, TaskState::COMPLETED);
    auto readyTask = makeTaskInState(5, TaskState::READY);

    LowestTaskIdScheduler scheduler;
    const Task* selected = scheduler.selectNextTask({&completed, &readyTask});
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->getId(), 5);
}

TEST(SchedulerTest, OnlyCompletedTasksReturnsNull) {
    auto completed = makeTaskInState(1, TaskState::COMPLETED);
    LowestTaskIdScheduler scheduler;
    EXPECT_EQ(scheduler.selectNextTask({&completed}), nullptr);
}

TEST(SchedulerTest, NullEntriesAreIgnored) {
    auto readyTask = makeTaskInState(4, TaskState::READY);
    LowestTaskIdScheduler scheduler;
    const Task* selected = scheduler.selectNextTask({nullptr, &readyTask, nullptr});
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->getId(), 4);
}

TEST(SchedulerTest, DeterministicRepeatedSelection) {
    auto a = makeTaskInState(9, TaskState::READY);
    auto b = makeTaskInState(2, TaskState::READY);
    auto c = makeTaskInState(6, TaskState::READY);

    LowestTaskIdScheduler scheduler;
    std::vector<const Task*> eligible = {&a, &b, &c};
    for (int i = 0; i < 100; ++i) {
        const Task* selected = scheduler.selectNextTask(eligible);
        ASSERT_NE(selected, nullptr);
        EXPECT_EQ(selected->getId(), 2);
    }
}

TEST(SchedulerTest, DoesNotModifyTaskState) {
    auto a = makeTaskInState(5, TaskState::READY);
    auto b = makeTaskInState(8, TaskState::WAITING_IO);
    auto c = makeTaskInState(2, TaskState::COMPLETED);

    const TaskState beforeA = a.getState();
    const TaskState beforeB = b.getState();
    const TaskState beforeC = c.getState();

    LowestTaskIdScheduler scheduler;
    (void)scheduler.selectNextTask({&a, &b, &c});

    EXPECT_EQ(a.getState(), beforeA);
    EXPECT_EQ(b.getState(), beforeB);
    EXPECT_EQ(c.getState(), beforeC);
}