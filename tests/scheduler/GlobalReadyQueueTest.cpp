#include <gtest/gtest.h>
#include <vector>

#include "src/core/Task.h"
#include "src/scheduler/GlobalReadyQueue.h"

using namespace ahs;

namespace {

// A few READY tasks with distinct (arrival, id) keys.
std::vector<Task> makeReadyTasks() {
    std::vector<Task> tasks;
    tasks.emplace_back(0, 0, 1, 10, 10, 5);
    tasks.emplace_back(1, 5, 1, 10, 10, 5);
    tasks.emplace_back(2, 2, 1, 10, 10, 5);
    for (Task& task : tasks) {
        task.addPhase(PhaseType::CPU, 5);
        task.setState(TaskState::READY);
    }
    return tasks;
}

} // namespace

// ---------------------------------------------------------------------------
// READY-state gate
// ---------------------------------------------------------------------------

TEST(GlobalReadyQueueTest, EnqueueIgnoresNonReadyTasks) {
    GlobalReadyQueue queue;

    Task newTask(0, 0, 1, 10, 10, 5);
    newTask.addPhase(PhaseType::CPU, 5);
    // Default state is NEW: must not enter the queue.
    queue.enqueue(&newTask);
    EXPECT_EQ(queue.size(), 0u);
    EXPECT_TRUE(queue.empty());

    const Task* peeked = queue.peek();
    EXPECT_EQ(peeked, nullptr);
    EXPECT_EQ(queue.dequeue(), nullptr);
}

TEST(GlobalReadyQueueTest, EnqueueAcceptsReadyTasks) {
    GlobalReadyQueue queue;
    std::vector<Task> tasks = makeReadyTasks();

    queue.enqueue(&tasks[0]);
    EXPECT_EQ(queue.size(), 1u);
    EXPECT_FALSE(queue.empty());
    EXPECT_EQ(queue.peek(), &tasks[0]);
}

// ---------------------------------------------------------------------------
// Duplicate prevention
// ---------------------------------------------------------------------------

TEST(GlobalReadyQueueTest, EnqueueRejectsDuplicates) {
    GlobalReadyQueue queue;
    std::vector<Task> tasks = makeReadyTasks();

    queue.enqueue(&tasks[0]);
    queue.enqueue(&tasks[0]);
    EXPECT_EQ(queue.size(), 1u);
}

// ---------------------------------------------------------------------------
// Deterministic ordering
// ---------------------------------------------------------------------------

TEST(GlobalReadyQueueTest, OrdersByArrivalTimeThenTaskId) {
    GlobalReadyQueue queue;
    std::vector<Task> tasks = makeReadyTasks();
    // tasks[0]: arrival 0, tasks[2]: arrival 2, tasks[1]: arrival 5.
    // Insert out of arrival order; the queue must still be sorted.
    queue.enqueue(&tasks[1]);
    queue.enqueue(&tasks[0]);
    queue.enqueue(&tasks[2]);

    ASSERT_EQ(queue.size(), 3u);
    const auto& ordered = queue.tasks();
    ASSERT_EQ(ordered.size(), 3u);
    EXPECT_EQ(ordered[0]->getId(), 0);
    EXPECT_EQ(ordered[1]->getId(), 2);
    EXPECT_EQ(ordered[2]->getId(), 1);

    // Dequeue order follows the same deterministic sequence.
    ASSERT_EQ(queue.dequeue(), &tasks[0]);
    ASSERT_EQ(queue.dequeue(), &tasks[2]);
    ASSERT_EQ(queue.dequeue(), &tasks[1]);
    EXPECT_TRUE(queue.empty());
}

TEST(GlobalReadyQueueTest, SameArrivalTimeBreaksByTaskId) {
    GlobalReadyQueue queue;
    std::vector<Task> tasks;
    tasks.emplace_back(3, 0, 1, 10, 10, 5);
    tasks.emplace_back(1, 0, 1, 10, 10, 5);
    for (Task& task : tasks) {
        task.addPhase(PhaseType::CPU, 5);
        task.setState(TaskState::READY);
    }

    queue.enqueue(&tasks[0]); // id 3
    queue.enqueue(&tasks[1]); // id 1

    ASSERT_EQ(queue.size(), 2u);
    EXPECT_EQ(queue.tasks()[0]->getId(), 1);
    EXPECT_EQ(queue.tasks()[1]->getId(), 3);
}

TEST(GlobalReadyQueueTest, OrderIsDeterministicAcrossInsertionOrders) {
    GlobalReadyQueue first;
    GlobalReadyQueue second;
    std::vector<Task> tasks = makeReadyTasks();

    first.enqueue(&tasks[0]);
    first.enqueue(&tasks[1]);
    first.enqueue(&tasks[2]);

    second.enqueue(&tasks[2]);
    second.enqueue(&tasks[0]);
    second.enqueue(&tasks[1]);

    ASSERT_EQ(first.size(), 3u);
    ASSERT_EQ(second.size(), 3u);
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_EQ(first.tasks()[i], second.tasks()[i]);
    }
}

// ---------------------------------------------------------------------------
// Removal semantics
// ---------------------------------------------------------------------------

TEST(GlobalReadyQueueTest, RemoveByTaskIdRemovesExactlyThatTask) {
    GlobalReadyQueue queue;
    std::vector<Task> tasks = makeReadyTasks();
    queue.enqueue(&tasks[0]);
    queue.enqueue(&tasks[1]);
    queue.enqueue(&tasks[2]);

    const Task* removed = queue.removeByTaskId(1);
    ASSERT_NE(removed, nullptr);
    EXPECT_EQ(removed->getId(), 1);

    ASSERT_EQ(queue.size(), 2u);
    EXPECT_EQ(queue.tasks()[0]->getId(), 0);
    EXPECT_EQ(queue.tasks()[1]->getId(), 2);

    // Removing again returns nullptr: the task is gone exactly once.
    EXPECT_EQ(queue.removeByTaskId(1), nullptr);
}

TEST(GlobalReadyQueueTest, RemoveAbsentTaskReturnsNullptr) {
    GlobalReadyQueue queue;
    std::vector<Task> tasks = makeReadyTasks();
    queue.enqueue(&tasks[0]);
    EXPECT_EQ(queue.removeByTaskId(99), nullptr);
    EXPECT_EQ(queue.size(), 1u);
}

// ---------------------------------------------------------------------------
// Empty-queue safety
// ---------------------------------------------------------------------------

TEST(GlobalReadyQueueTest, EmptyQueueOperationsAreSafe) {
    GlobalReadyQueue queue;
    EXPECT_TRUE(queue.empty());
    EXPECT_EQ(queue.size(), 0u);
    EXPECT_EQ(queue.peek(), nullptr);
    EXPECT_EQ(queue.dequeue(), nullptr);
    EXPECT_EQ(queue.removeByTaskId(0), nullptr);
    EXPECT_EQ(queue.tasks().size(), 0u);
    queue.clear();
    EXPECT_TRUE(queue.empty());
}