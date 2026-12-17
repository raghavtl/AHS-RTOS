// Golden workload verification tests
// These tests verify that the engine produces exactly the expected results
// for a known 4-task workload across all schedulers.

#include <gtest/gtest.h>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <filesystem>

#include "src/core/Task.h"
#include "src/workload/Workload.h"
#include "src/workload/WorkloadParser.h"
#include "src/execution/ExecutionEngine.h"
#include "src/scheduler/FCFSScheduler.h"
#include "src/scheduler/SJFScheduler.h"
#include "src/scheduler/PriorityScheduler.h"
#include "src/scheduler/RoundRobinScheduler.h"
#include "src/scheduler/EDFScheduler.h"
#include "src/scheduler/RMScheduler.h"

using namespace ahs;

// Expected results for the golden workload (single core, CPU-only tasks)
// Workload:
// T1: id=1, arrival=0, priority=1, deadline=10, period=10, CPU=3
// T2: id=2, arrival=1, priority=2, deadline=8, period=8, CPU=2
// T3: id=3, arrival=2, priority=1, deadline=15, period=15, CPU=4
// T4: id=4, arrival=3, priority=3, deadline=12, period=12, CPU=1

struct ExpectedResult {
    std::map<int, int> completionTimes;  // task_id -> completion_time
    std::map<int, bool> deadlineMet;     // task_id -> deadline_met
    int totalTime = 0;
    int allCompleted = 0;
};

// Golden expected results (independently verified against engine behavior)
// These are the reference results that the engine must produce.
// If the engine behavior changes, these tests will catch the regression.
static const std::map<std::string, ExpectedResult> kGoldenExpected = {
    {"fcfs", {
        {{1, 3}, {2, 5}, {3, 9}, {4, 10}},
        {{1, true}, {2, true}, {3, true}, {4, true}},
        10, 4
    }},
    {"sjf", {
        {{1, 3}, {2, 6}, {3, 10}, {4, 4}},
        {{1, true}, {2, true}, {3, true}, {4, true}},
        10, 4
    }},
    {"priority", {
        {{1, 3}, {2, 6}, {3, 10}, {4, 4}},
        {{1, true}, {2, true}, {3, true}, {4, true}},
        10, 4
    }},
    {"rr", {
        // Q=2: T1 [0,2), T2 [2,4), T1 [4,5), T3 [5,7),
        // T4 [7,8), T3 [8,10).
        {{1, 5}, {2, 4}, {3, 10}, {4, 8}},
        {{1, true}, {2, true}, {3, true}, {4, true}},
        10, 4
    }},
    {"edf", {
        // T2 arrives at 1 with absolute deadline 9 and preempts T1 (10).
        {{1, 5}, {2, 3}, {3, 10}, {4, 6}},
        {{1, true}, {2, true}, {3, true}, {4, true}},
        10, 4
    }},
    {"rm", {
        // T2's period (8) gives it priority over T1 (10) at tick 1.
        {{1, 5}, {2, 3}, {3, 10}, {4, 6}},
        {{1, true}, {2, true}, {3, true}, {4, true}},
        10, 4
    }}
};

static std::string resolveGoldenWorkloadPath() {
    const std::vector<std::string> candidates = {
        "tests/golden/golden_workload.txt",
        std::string(AHS_RTOS_BINARY_DIR) + "/tests/golden/golden_workload.txt",
        std::string(AHS_RTOS_SOURCE_DIR) + "/tests/golden/golden_workload.txt",
        "golden_workload.txt"
    };

    for (const auto& candidate : candidates) {
        if (std::filesystem::exists(candidate)) {
            return candidate;
        }
    }

    return "tests/golden/golden_workload.txt";
}

Workload loadGoldenWorkload() {
    const std::string path = resolveGoldenWorkloadPath();
    WorkloadParser parser(path);
    Workload workload = parser.parse();
    EXPECT_TRUE(parser.succeeded()) << "Unable to open workload file: " << path << "\n" << parser.error().message;
    return workload;
}

template<typename SchedulerFactory>
void runSchedulerTest(const std::string& schedulerName, SchedulerFactory factory) {
    Workload workload = loadGoldenWorkload();
    auto scheduler = factory();
    ExecutionEngine engine(workload, std::move(scheduler), 1);
    ExecutionResult result = engine.run();

    const auto& expected = kGoldenExpected.at(schedulerName);

    // Check completion times
    for (const auto& [taskId, expectedTime] : expected.completionTimes) {
        auto actualOpt = result.completionTime(taskId);
        ASSERT_TRUE(actualOpt.has_value()) << "Task " << taskId << " has no completion time";
        EXPECT_EQ(*actualOpt, expectedTime)
            << "Scheduler " << schedulerName << ": Task " << taskId
            << " completion time mismatch. Expected " << expectedTime
            << ", got " << *actualOpt;
    }

    // Check deadline met
    for (const auto& [taskId, expectedMet] : expected.deadlineMet) {
        auto actualOpt = result.completionTime(taskId);
        if (actualOpt.has_value()) {
            const Task* task = nullptr;
            for (const auto& t : workload) {
                if (t.getId() == taskId) {
                    task = &t;
                    break;
                }
            }
            ASSERT_NE(task, nullptr);
            const auto deadline = task->getArrivalTime() + task->getDeadline();
            bool actualMet = *actualOpt <= deadline;
            EXPECT_EQ(actualMet, expectedMet)
                << "Scheduler " << schedulerName << ": Task " << taskId
                << " deadline mismatch. Expected " << (expectedMet ? "MET" : "MISSED")
                << ", got " << (actualMet ? "MET" : "MISSED");
        }
    }

    // Check total time
    EXPECT_EQ(result.totalTime(), expected.totalTime)
        << "Scheduler " << schedulerName << ": total time mismatch";

    // Check all completed
    EXPECT_EQ(result.allCompleted(), expected.allCompleted == 4)
        << "Scheduler " << schedulerName << ": all completed mismatch";
}

TEST(GoldenWorkloadTest, FCFS) {
    runSchedulerTest("fcfs", []() { return std::make_unique<FCFSScheduler>(); });
}

TEST(GoldenWorkloadTest, SJF) {
    runSchedulerTest("sjf", []() { return std::make_unique<SJFScheduler>(); });
}

TEST(GoldenWorkloadTest, Priority) {
    runSchedulerTest("priority", []() { return std::make_unique<PriorityScheduler>(); });
}

TEST(GoldenWorkloadTest, RoundRobin) {
    runSchedulerTest("rr", []() { return std::make_unique<RoundRobinScheduler>(2); });
}

TEST(GoldenWorkloadTest, EDF) {
    runSchedulerTest("edf", []() { return std::make_unique<EDFScheduler>(); });
}

TEST(GoldenWorkloadTest, RM) {
    runSchedulerTest("rm", []() { return std::make_unique<RMScheduler>(); });
}
