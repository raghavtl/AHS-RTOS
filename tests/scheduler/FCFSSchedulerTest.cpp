#include <gtest/gtest.h>
#include "src/core/Task.h"
#include "src/scheduler/FCFSScheduler.h"

using namespace ahs;

namespace {

Task makeTask(int id, int arrival, TaskState state = TaskState::READY) {
    Task task(id, arrival);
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

TEST(FCFSSchedulerTest, Name) {
    FCFSScheduler s;
    EXPECT_EQ(s.name(), "FCFS");
}

TEST(FCFSSchedulerTest, EmptySetReturnsNull) {
    FCFSScheduler s;
    EXPECT_EQ(s.selectNextTask({}), nullptr);
}

TEST(FCFSSchedulerTest, SingleReadyTask) {
    auto t = makeTask(1, 0);
    FCFSScheduler s;
    const Task* r = s.selectNextTask({&t});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(FCFSSchedulerTest, SelectsEarliestArrival) {
    auto t1 = makeTask(1, 10);
    auto t2 = makeTask(2, 2);
    auto t3 = makeTask(3, 5);
    FCFSScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // arrival=2 is earliest
}

TEST(FCFSSchedulerTest, EqualArrivalTieBreaksLowestId) {
    auto t1 = makeTask(5, 0);
    auto t2 = makeTask(2, 0);
    auto t3 = makeTask(8, 0);
    FCFSScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // lowest ID among equal arrivals
}

TEST(FCFSSchedulerTest, IgnoresNonReadyTasks) {
    auto newT   = makeTask(1, 0, TaskState::NEW);
    auto running = makeTask(2, 0, TaskState::RUNNING);
    auto waiting = makeTask(3, 0, TaskState::WAITING_IO);
    auto ready   = makeTask(4, 0, TaskState::READY);
    FCFSScheduler s;
    const Task* r = s.selectNextTask({&newT, &running, &waiting, &ready});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 4);
}

TEST(FCFSSchedulerTest, IgnoresCompletedTasks) {
    auto c = makeTask(1, 0, TaskState::COMPLETED);
    auto r2 = makeTask(2, 5);
    FCFSScheduler s;
    const Task* r = s.selectNextTask({&c, &r2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}

TEST(FCFSSchedulerTest, OnlyCompletedReturnsNull) {
    auto c = makeTask(1, 0, TaskState::COMPLETED);
    FCFSScheduler s;
    EXPECT_EQ(s.selectNextTask({&c}), nullptr);
}

TEST(FCFSSchedulerTest, NullEntriesIgnored) {
    auto t = makeTask(3, 0);
    FCFSScheduler s;
    const Task* r = s.selectNextTask({nullptr, &t, nullptr});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);
}

TEST(FCFSSchedulerTest, Deterministic) {
    auto t1 = makeTask(1, 5);
    auto t2 = makeTask(2, 3);
    auto t3 = makeTask(3, 7);
    FCFSScheduler s;
    std::vector<const Task*> eligible = {&t1, &t2, &t3};
    for (int i = 0; i < 100; ++i) {
        const Task* r = s.selectNextTask(eligible);
        ASSERT_NE(r, nullptr);
        EXPECT_EQ(r->getId(), 2);  // always earliest arrival
    }
}

TEST(FCFSSchedulerTest, DoesNotModifyTaskState) {
    auto a = makeTask(1, 0, TaskState::READY);
    auto b = makeTask(2, 5, TaskState::READY);
    TaskState beforeA = a.getState();
    TaskState beforeB = b.getState();
    FCFSScheduler s;
    (void)s.selectNextTask({&a, &b});
    EXPECT_EQ(a.getState(), beforeA);
    EXPECT_EQ(b.getState(), beforeB);
}

TEST(FCFSSchedulerTest, NonSequentialIds) {
    auto t10 = makeTask(10, 0);
    auto t3  = makeTask(3, 0);
    auto t7  = makeTask(7, 0);
    FCFSScheduler s;
    const Task* r = s.selectNextTask({&t10, &t3, &t7});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);
}

TEST(FCFSSchedulerTest, LargeTaskSet) {
    std::vector<Task> tasks;
    for (int i = 0; i < 50; ++i) {
        tasks.push_back(makeTask(i + 1, 50 - i));
    }
    FCFSScheduler s;
    std::vector<const Task*> eligible;
    for (auto& t : tasks) eligible.push_back(&t);
    const Task* r = s.selectNextTask(eligible);
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 50);  // arrival=1 (earliest)
}
