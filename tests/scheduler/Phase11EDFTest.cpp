#include <gtest/gtest.h>
#include "src/core/Task.h"
#include "src/scheduler/EDFScheduler.h"

// Phase 11: EDF (Earliest Deadline First) unit tests.
//
// The scheduler must select the READY task with the earliest ABSOLUTE
// deadline (arrival time + relative deadline), resolving ties with the
// project convention: earliest arrival, then lowest task ID.
using namespace ahs;

namespace {

Task makeTask(int id, int arrival, int deadline) {
    Task task(id, arrival, 0, deadline, 0, 0);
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

TEST(Phase11EDFTest, Name) {
    EDFScheduler s;
    EXPECT_EQ(s.name(), "EDF");
}

TEST(Phase11EDFTest, EmptySetReturnsNull) {
    EDFScheduler s;
    EXPECT_EQ(s.selectNextTask({}), nullptr);
}

TEST(Phase11EDFTest, SingleReadyTask) {
    auto t = makeTask(1, 0, 20);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(Phase11EDFTest, AbsoluteDeadlineBeatsRelativeDeadline) {
    // t1: arrival 0, relative 10  -> absolute 10
    // t2: arrival 2, relative 9   -> absolute 11
    // Relative deadlines order t2 first; ABSOLUTE deadlines order t1 first.
    // EDF must follow the absolute deadline.
    auto t1 = makeTask(1, 0, 10);
    auto t2 = makeTask(2, 2, 9);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(Phase11EDFTest, SelectsEarliestAbsoluteDeadline) {
    // Absolute deadlines: t1 = 0+30 = 30, t2 = 10+10 = 20, t3 = 2+20 = 22.
    auto t1 = makeTask(1, 0, 30);
    auto t2 = makeTask(2, 10, 10);
    auto t3 = makeTask(3, 2, 20);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);  // absolute deadline 20 is earliest
}

TEST(Phase11EDFTest, EqualAbsoluteDeadlineTieBreaksByArrival) {
    // Absolute deadlines are equal (20) but t1 arrived first; the waiting
    // task must win the tie.
    auto t1 = makeTask(1, 0, 20);
    auto t2 = makeTask(2, 5, 15);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(Phase11EDFTest, EqualAbsoluteDeadlineAndArrivalTieBreaksLowestId) {
    auto t1 = makeTask(5, 0, 20);
    auto t2 = makeTask(2, 0, 20);
    auto t3 = makeTask(8, 0, 20);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}

TEST(Phase11EDFTest, IgnoresNonReadyTasks) {
    auto newT    = makeTaskInState(1, TaskState::NEW);
    auto running = makeTaskInState(2, TaskState::RUNNING);
    auto waiting = makeTaskInState(3, TaskState::WAITING_IO);
    auto ready   = makeTask(4, 0, 50);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&newT, &running, &waiting, &ready});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 4);
}

TEST(Phase11EDFTest, IgnoresCompletedTasks) {
    auto c  = makeTaskInState(1, TaskState::COMPLETED);
    auto r2 = makeTask(2, 0, 15);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&c, &r2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 2);
}

TEST(Phase11EDFTest, NullEntriesIgnored) {
    auto t = makeTask(3, 0, 25);
    EDFScheduler s;
    const Task* r = s.selectNextTask({nullptr, &t, nullptr});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);
}

TEST(Phase11EDFTest, DeterministicRepeatedSelection) {
    auto t1 = makeTask(1, 2, 30);
    auto t2 = makeTask(2, 0, 10);
    auto t3 = makeTask(3, 1, 20);
    EDFScheduler s;
    std::vector<const Task*> eligible = {&t1, &t2, &t3};
    for (int i = 0; i < 100; ++i) {
        const Task* r = s.selectNextTask(eligible);
        ASSERT_NE(r, nullptr);
        EXPECT_EQ(r->getId(), 2);
    }
}

TEST(Phase11EDFTest, SelectionIndependentOfVectorOrder) {
    auto t1 = makeTask(1, 0, 30);
    auto t2 = makeTask(2, 5, 10);
    auto t3 = makeTask(3, 2, 20);
    EDFScheduler s;
    const Task* a = s.selectNextTask({&t1, &t2, &t3});
    const Task* b = s.selectNextTask({&t3, &t1, &t2});
    const Task* c = s.selectNextTask({&t2, &t3, &t1});
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    ASSERT_NE(c, nullptr);
    EXPECT_EQ(a->getId(), b->getId());
    EXPECT_EQ(b->getId(), c->getId());
}

TEST(Phase11EDFTest, DoesNotModifyTaskState) {
    auto a = makeTask(1, 0, 20);
    auto b = makeTask(2, 3, 10);
    const TaskState beforeA = a.getState();
    const TaskState beforeB = b.getState();
    EDFScheduler s;
    (void)s.selectNextTask({&a, &b});
    EXPECT_EQ(a.getState(), beforeA);
    EXPECT_EQ(b.getState(), beforeB);
}

TEST(Phase11EDFTest, NonSequentialIds) {
    auto t10 = makeTask(10, 0, 50);
    auto t3  = makeTask(3, 0, 10);
    auto t7  = makeTask(7, 0, 30);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t10, &t3, &t7});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);  // absolute deadline 10
}

TEST(Phase11EDFTest, LargeTaskSet) {
    std::vector<Task> tasks;
    for (int i = 0; i < 50; ++i) {
        tasks.push_back(makeTask(i + 1, 0, 100 - i));
    }
    EDFScheduler s;
    std::vector<const Task*> eligible;
    for (auto& t : tasks) {
        eligible.push_back(&t);
    }
    const Task* r = s.selectNextTask(eligible);
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 50);  // absolute deadline 50
}

TEST(Phase11EDFTest, ExtremeValuesNoOverflow) {
    // arrival + relative deadline would overflow a 32-bit int:
    //    t1: 2'000'000'000 + 2'000'000'000 (int overflow -> +705'032'704)
    //    t2: 1'500'000'000 + 1'500'000'000 (int overflow -> -1'294'967'296)
    //    t3:   600'000'000 +   600'000'000 (no overflow -> 1'200'000'000)
    // Overflowing int arithmetic would order t1 first; the scheduler must
    // compare wide sums: t1 = 4'000'000'000, t2 = 3'000'000'000,
    // t3 = 1'200'000'000, so t3 wins.
    auto t1 = makeTask(1, 2000000000, 2000000000);
    auto t2 = makeTask(2, 1500000000, 1500000000);
    auto t3 = makeTask(3, 600000000, 600000000);
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2, &t3});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 3);
}

TEST(Phase11EDFTest, ZeroRelativeDeadlineDefensive) {
    // A zero relative deadline makes the absolute deadline equal to the
    // arrival time; selection must remain deterministic.
    auto t1 = makeTask(1, 5, 0);   // absolute 5
    auto t2 = makeTask(2, 0, 10);  // absolute 10
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}

TEST(Phase11EDFTest, NegativeDeadlineDefensive) {
    // Defensive behavior for a direct-constructed task: the absolute
    // deadline is arrival + deadline and ordering remains deterministic.
    auto t1 = makeTask(1, 0, -5);   // absolute -5
    auto t2 = makeTask(2, 0, 10);   // absolute 10
    EDFScheduler s;
    const Task* r = s.selectNextTask({&t1, &t2});
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->getId(), 1);
}
