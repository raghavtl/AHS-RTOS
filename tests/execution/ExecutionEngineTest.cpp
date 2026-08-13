#include <gtest/gtest.h>
#include <memory>
#include "src/core/Task.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/SimulationClock.h"
#include "src/scheduler/Scheduler.h"
#include "src/workload/Workload.h"

using namespace ahs;

namespace {

// Test-only scheduler that picks the READY task with the HIGHEST ID.
// Used to prove the engine delegates dispatch decisions to its Scheduler
// instead of hard-coding lowest-ID selection.
class HighestTaskIdScheduler : public Scheduler {
public:
    std::string name() const override { return "HighestTaskId"; }
    const Task* selectNextTask(const std::vector<const Task*>& eligibleTasks) const override {
        const Task* selected = nullptr;
        for (const Task* task : eligibleTasks) {
            if (task == nullptr || task->getState() != TaskState::READY) {
                continue;
            }
            if (selected == nullptr || task->getId() > selected->getId()) {
                selected = task;
            }
        }
        return selected;
    }
};

} // namespace

static Workload makeWorkload(std::initializer_list<Task> tasks) {
    Workload workload;
    for (const auto& task : tasks) {
        workload.addTask(task);
    }
    return workload;
}

static Task makeTask(int id, int arrival, std::initializer_list<std::pair<PhaseType, int>> phases) {
    Task task(id, arrival);
    for (const auto& [type, duration] : phases) {
        task.addPhase(type, duration);
    }
    return task;
}

static ExecutionEngine makeEngine(const Workload& workload) {
    return ExecutionEngine(workload, std::make_unique<LowestTaskIdScheduler>());
}

static const TraceEvent& findEvent(const ExecutionResult& result, EventType type) {
    for (const auto& event : result.trace()) {
        if (event.type == type) {
            return event;
        }
    }
    ADD_FAILURE() << "event not found";
    static const TraceEvent dummy{std::nullopt, type, 0, 0, std::nullopt, std::nullopt};
    return dummy;
}

TEST(ExecutionEngineTest, EmptyWorkload) {
    Workload workload;
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.taskCount(), 0u);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.totalTime(), 0);
    EXPECT_EQ(result.cpuBusyTime(), 0);
    EXPECT_EQ(result.cpuIdleTime(), 0);
    EXPECT_TRUE(result.trace().empty());
}

TEST(ExecutionEngineTest, SingleCpuOnlyTask) {
    auto workload = makeWorkload({makeTask(1, 0, {{PhaseType::CPU, 5}})});
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 5);
    EXPECT_EQ(result.cpuBusyTime(), 5);
    EXPECT_EQ(result.cpuIdleTime(), 0);
    EXPECT_TRUE(result.allCompleted());
    EXPECT_EQ(result.completionTime(1), 5);

    ASSERT_EQ(result.trace().size(), 4u);
    EXPECT_EQ(result.trace()[0].type, EventType::TASK_ARRIVED);
    EXPECT_EQ(*result.trace()[0].taskId, 1);
    EXPECT_EQ(result.trace()[0].startTime, 0);
    EXPECT_EQ(result.trace()[1].type, EventType::CPU_STARTED);
    EXPECT_EQ(result.trace()[1].startTime, 0);
    EXPECT_EQ(result.trace()[2].type, EventType::CPU_COMPLETED);
    EXPECT_EQ(result.trace()[2].endTime, 5);
    EXPECT_EQ(result.trace()[3].type, EventType::TASK_COMPLETED);
    EXPECT_EQ(result.trace()[3].startTime, 5);
    EXPECT_EQ(*result.trace()[3].state, TaskState::COMPLETED);
}

TEST(ExecutionEngineTest, TaskDoesNotExecuteBeforeArrival) {
    auto workload = makeWorkload({makeTask(1, 3, {{PhaseType::CPU, 4}})});
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 7);
    EXPECT_EQ(result.cpuBusyTime(), 4);
    EXPECT_EQ(result.cpuIdleTime(), 3);

    const auto& idle = findEvent(result, EventType::CPU_IDLE);
    EXPECT_EQ(idle.startTime, 0);
    EXPECT_EQ(idle.endTime, 3);

    const auto& started = findEvent(result, EventType::CPU_STARTED);
    EXPECT_EQ(started.startTime, 3);
    EXPECT_EQ(result.completionTime(1), 7);
}

TEST(ExecutionEngineTest, CpuIoTransition) {
    auto workload = makeWorkload({makeTask(1, 0, {{PhaseType::CPU, 4}, {PhaseType::IO, 2}, {PhaseType::CPU, 3}})});
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 9);
    EXPECT_EQ(result.cpuBusyTime(), 7);
    EXPECT_EQ(result.cpuIdleTime(), 2);

    const auto& ioStart = findEvent(result, EventType::IO_STARTED);
    EXPECT_EQ(ioStart.startTime, 4);
    const auto& ioComplete = findEvent(result, EventType::IO_COMPLETED);
    EXPECT_EQ(ioComplete.startTime, 6);
    std::vector<int> cpuStarts;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED) {
            cpuStarts.push_back(event.startTime);
        }
    }
    ASSERT_EQ(cpuStarts.size(), 2u);
    EXPECT_EQ(cpuStarts[0], 0);
    EXPECT_EQ(cpuStarts[1], 6);
    EXPECT_EQ(result.completionTime(1), 9);
}

TEST(ExecutionEngineTest, MultipleCpuIoPhases) {
    auto workload = makeWorkload({makeTask(1, 0,
        {{PhaseType::CPU, 2}, {PhaseType::IO, 1}, {PhaseType::CPU, 3}, {PhaseType::IO, 2}, {PhaseType::CPU, 1}})});
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 9);
    EXPECT_EQ(result.cpuBusyTime(), 6);
    EXPECT_EQ(result.cpuIdleTime(), 3);
    EXPECT_EQ(result.completionTime(1), 9);
    EXPECT_TRUE(result.allCompleted());
}

TEST(ExecutionEngineTest, ConsecutiveCpuPhasesDoNotReleaseCpu) {
    auto workload = makeWorkload({makeTask(1, 0, {{PhaseType::CPU, 2}, {PhaseType::CPU, 3}})});
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 5);
    EXPECT_EQ(result.cpuBusyTime(), 5);
    EXPECT_EQ(result.cpuIdleTime(), 0);

    std::size_t cpuStarts = 0;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED) {
            ++cpuStarts;
        }
    }
    EXPECT_EQ(cpuStarts, 2u);

    EXPECT_EQ(result.trace().back().type, EventType::TASK_COMPLETED);
    EXPECT_EQ(result.trace().back().startTime, 5);
    EXPECT_EQ(result.completionTime(1), 5);
}

TEST(ExecutionEngineTest, SameArrivalTime) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 4}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 6);
    EXPECT_EQ(result.cpuBusyTime(), 6);
    EXPECT_EQ(result.cpuIdleTime(), 0);
    EXPECT_EQ(result.completionTime(1), 4);
    EXPECT_EQ(result.completionTime(2), 6);
}

TEST(ExecutionEngineTest, DifferentArrivalTimes) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 5}}),
        makeTask(2, 3, {{PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 7);
    EXPECT_EQ(result.cpuBusyTime(), 7);
    EXPECT_EQ(result.cpuIdleTime(), 0);

    const auto& arrived = findEvent(result, EventType::TASK_ARRIVED);
    EXPECT_EQ(*arrived.taskId, 1);

    bool task2startsAfterArrival = true;
    bool task2started = false;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED && *event.taskId == 2) {
            task2started = true;
            task2startsAfterArrival = event.startTime >= 3;
        }
    }
    EXPECT_TRUE(task2started);
    EXPECT_TRUE(task2startsAfterArrival);
    EXPECT_EQ(result.completionTime(2), 7);
}

TEST(ExecutionEngineTest, IoDoesNotConsumeCpuTime) {
    auto workload = makeWorkload({makeTask(1, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 4}})});
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.cpuBusyTime(), 3);
    EXPECT_EQ(result.cpuIdleTime(), 4);
    EXPECT_EQ(result.totalTime(), 7);
}

TEST(ExecutionEngineTest, CpuIdlePeriod) {
    auto workload = makeWorkload({makeTask(1, 10, {{PhaseType::CPU, 3}})});
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 13);
    EXPECT_EQ(result.cpuBusyTime(), 3);
    EXPECT_EQ(result.cpuIdleTime(), 10);

    const auto& idle = findEvent(result, EventType::CPU_IDLE);
    EXPECT_EQ(idle.startTime, 0);
    EXPECT_EQ(idle.endTime, 10);
}

TEST(ExecutionEngineTest, LeadingIoPhaseDoesNotUseCpu) {
    auto workload = makeWorkload({makeTask(5, 5, {{PhaseType::IO, 3}, {PhaseType::CPU, 2}})});
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 10);
    EXPECT_EQ(result.cpuBusyTime(), 2);
    EXPECT_EQ(result.cpuIdleTime(), 8);
    EXPECT_EQ(result.completionTime(5), 10);

    const auto& ioStart = findEvent(result, EventType::IO_STARTED);
    EXPECT_EQ(ioStart.startTime, 5);

    std::vector<int> cpuStarts;
    for (const auto& event : result.trace()) {
        if (event.type == EventType::CPU_STARTED) {
            cpuStarts.push_back(event.startTime);
        }
    }
    ASSERT_EQ(cpuStarts.size(), 1u);
    EXPECT_EQ(cpuStarts[0], 8);
}

TEST(ExecutionEngineTest, SimultaneousCpuCompletionAndIoCompletion) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 4}, {PhaseType::CPU, 2}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 4}, {PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 10);
    EXPECT_EQ(result.cpuBusyTime(), 8);
    EXPECT_EQ(result.cpuIdleTime(), 2);
    EXPECT_EQ(result.completionTime(1), 8);
    EXPECT_EQ(result.completionTime(2), 10);

    bool cpuCompletionBeforeIoCompletion = false;
    for (std::size_t i = 0; i < result.trace().size(); ++i) {
        const auto& event = result.trace()[i];
        if (event.type == EventType::CPU_COMPLETED && event.startTime == 8) {
            EXPECT_EQ(*event.taskId, 1);
            ASSERT_LT(i + 1, result.trace().size());
            EXPECT_EQ(result.trace()[i + 1].type, EventType::TASK_COMPLETED);
            cpuCompletionBeforeIoCompletion = result.trace()[i + 1].type == EventType::TASK_COMPLETED;
            break;
        }
    }
    EXPECT_TRUE(cpuCompletionBeforeIoCompletion);
}

TEST(ExecutionEngineTest, MultipleTasksFillIoGap) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 4}, {PhaseType::CPU, 3}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 10);
    EXPECT_EQ(result.cpuBusyTime(), 8);
    EXPECT_EQ(result.cpuIdleTime(), 2);
    EXPECT_EQ(result.completionTime(1), 10);
    EXPECT_EQ(result.completionTime(2), 5);
}

TEST(ExecutionEngineTest, SimultaneousEventsAtSameTime) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 1}, {PhaseType::CPU, 3}}),
        makeTask(2, 3, {{PhaseType::CPU, 5}}),
    });
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    EXPECT_EQ(result.totalTime(), 11);
    EXPECT_EQ(result.cpuBusyTime(), 10);
    EXPECT_EQ(result.cpuIdleTime(), 1);
    EXPECT_EQ(result.completionTime(1), 6);
    EXPECT_EQ(result.completionTime(2), 11);
}

TEST(ExecutionEngineTest, DeterministicRepeatedExecution) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 3}, {PhaseType::IO, 4}, {PhaseType::CPU, 3}}),
        makeTask(2, 2, {{PhaseType::CPU, 5}}),
        makeTask(3, 5, {{PhaseType::CPU, 1}, {PhaseType::IO, 2}, {PhaseType::CPU, 2}}),
    });
    auto engine = makeEngine(workload);

    const auto first = engine.run();
    const auto second = engine.run();

    EXPECT_EQ(first.totalTime(), second.totalTime());
    EXPECT_EQ(first.cpuBusyTime(), second.cpuBusyTime());
    EXPECT_EQ(first.cpuIdleTime(), second.cpuIdleTime());
    ASSERT_EQ(first.trace().size(), second.trace().size());
    for (std::size_t i = 0; i < first.trace().size(); ++i) {
        const auto& a = first.trace()[i];
        const auto& b = second.trace()[i];
        ASSERT_EQ(a.taskId.has_value(), b.taskId.has_value());
        if (a.taskId.has_value()) {
            EXPECT_EQ(*a.taskId, *b.taskId);
        }
        EXPECT_EQ(a.type, b.type);
        EXPECT_EQ(a.startTime, b.startTime);
        EXPECT_EQ(a.endTime, b.endTime);
    }
    EXPECT_EQ(first.completionTime(1), second.completionTime(1));
    EXPECT_EQ(first.completionTime(2), second.completionTime(2));
    EXPECT_EQ(first.completionTime(3), second.completionTime(3));
}

TEST(ExecutionEngineTest, TraceStateForTaskEvents) {
    auto workload = makeWorkload({makeTask(1, 0, {{PhaseType::CPU, 2}, {PhaseType::IO, 1}})});
    auto engine = makeEngine(workload);
    const auto result = engine.run();

    // 0 ARRIVED, 1 CPU_STARTED, 2 CPU_COMPLETED, 3 IO_STARTED, 4 CPU_IDLE, 5 IO_COMPLETED, 6 TASK_COMPLETED
    ASSERT_EQ(result.trace().size(), 7u);
    EXPECT_EQ(*result.trace()[0].state, TaskState::READY);
    EXPECT_EQ(*result.trace()[1].state, TaskState::RUNNING);
    EXPECT_EQ(*result.trace()[2].state, TaskState::RUNNING);
    EXPECT_EQ(*result.trace()[3].state, TaskState::WAITING_IO);
    EXPECT_FALSE(result.trace()[4].state.has_value());

    EXPECT_EQ(*result.trace()[5].state, TaskState::COMPLETED);
    EXPECT_EQ(*result.trace()[6].state, TaskState::COMPLETED);
}

TEST(ExecutionEngineTest, InvalidWorkloadTaskWithoutPhases) {
    Workload workload;
    workload.addTask(Task(1, 0));
    EXPECT_THROW(ExecutionEngine(workload, std::make_unique<LowestTaskIdScheduler>()), std::logic_error);
}

TEST(ExecutionEngineTest, InvalidWorkloadDuplicateTaskIds) {
    Task a(1, 0);
    a.addPhase(PhaseType::CPU, 2);
    Task b(1, 1);
    b.addPhase(PhaseType::CPU, 3);

    Workload workload;
    workload.addTask(a);
    workload.addTask(b);
    EXPECT_THROW(ExecutionEngine(workload, std::make_unique<LowestTaskIdScheduler>()), std::logic_error);
}

TEST(ExecutionEngineTest, SimulationClockPreventsBackwardsMovement) {
    SimulationClock clock;
    EXPECT_EQ(clock.now(), 0);
    clock.advance(0);
    EXPECT_EQ(clock.now(), 0);
    clock.advance(5);
    EXPECT_EQ(clock.now(), 5);
    clock.advanceTo(7);
    EXPECT_EQ(clock.now(), 7);
    clock.advanceTo(7);
    EXPECT_EQ(clock.now(), 7);
    EXPECT_THROW(clock.advance(-1), std::invalid_argument);
    EXPECT_THROW(clock.advanceTo(6), std::invalid_argument);
    EXPECT_EQ(clock.now(), 7);
}
TEST(ExecutionEngineTest, IoCompletionMovesTaskToReady)
{
    ahs::Workload workload;

    ahs::Task task(
        1,   // ID
        0,   // arrival
        1,   // priority
        20,  // deadline
        20,  // period
        5    // WCET
    );

    task.addPhase(ahs::PhaseType::CPU, 2);
    task.addPhase(ahs::PhaseType::IO, 3);
    task.addPhase(ahs::PhaseType::CPU, 1);

    workload.addTask(task);

    auto engine = makeEngine(workload);
    const ahs::ExecutionResult result = engine.run();

    bool foundIoCompletion = false;

    for (const auto& event : result.trace()) {
        if (event.type == ahs::EventType::IO_COMPLETED &&
            event.taskId.has_value() &&
            *event.taskId == 1) {

            foundIoCompletion = true;

            EXPECT_TRUE(event.state.has_value());
            EXPECT_EQ(*event.state, ahs::TaskState::READY);
        }
    }

    EXPECT_TRUE(foundIoCompletion);
}

TEST(ExecutionEngineTest, UsesProvidedScheduler) {
    auto workload = makeWorkload({
        makeTask(1, 0, {{PhaseType::CPU, 2}}),
        makeTask(2, 0, {{PhaseType::CPU, 2}}),
        makeTask(3, 0, {{PhaseType::CPU, 2}}),
    });

    ExecutionEngine engine(workload, std::make_unique<HighestTaskIdScheduler>());
    const auto result = engine.run();

    // The HighestTaskIdScheduler must run task 3 first; this proves the
    // engine delegated the dispatch decision instead of hard-coding
    // lowest-ID selection.
    EXPECT_EQ(result.completionTime(3), 2);
    EXPECT_EQ(result.completionTime(2), 4);
    EXPECT_EQ(result.completionTime(1), 6);
    EXPECT_EQ(result.totalTime(), 6);
    EXPECT_EQ(result.cpuBusyTime(), 6);
    EXPECT_EQ(result.cpuIdleTime(), 0);
}