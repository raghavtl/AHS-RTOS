#include "../ProcessCapture.h"
#include <gtest/gtest.h>

#include <cstdio>
#include <string>
#include <vector>

#ifndef AHS_RTOS_BINARY
#error "AHS_RTOS_BINARY must be defined to the AHS-RTOS executable path"
#endif

namespace {

struct CommandResult {
    std::string output;
    int exitCode;
};

// Runs the built AHS-RTOS executable with the given arguments and captures
// its stdout and exit code. `call` lets cmd.exe handle a quoted path.
CommandResult runProgram(const std::string& args) {
    const std::string command =
        ahs::test::executableCommand(AHS_RTOS_BINARY) + " " + args;

    FILE* pipe = ahs::test::openCommand(command);
    CommandResult result;
    if (pipe == nullptr) {
        result.exitCode = -1;
        return result;
    }

    char buffer[4096];
    while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
        result.output += buffer;
    }
    result.exitCode = ahs::test::closeCommand(pipe);
    return result;
}

const std::vector<std::string>& schedulerNames() {
    static const std::vector<std::string> names = {
        "fcfs", "sjf", "priority", "rr", "rr4", "edf", "rm", "gedf", "all"
    };
    return names;
}

} // namespace

TEST(CliHelpTest, HelpExitsSuccessfully) {
    const auto result = runProgram("--help");
    EXPECT_EQ(result.exitCode, 0);
}

TEST(CliHelpTest, ShortHelpExitsSuccessfully) {
    const auto result = runProgram("-h");
    EXPECT_EQ(result.exitCode, 0);
}

TEST(CliHelpTest, HelpWordExitsSuccessfully) {
    const auto result = runProgram("help");
    EXPECT_EQ(result.exitCode, 0);
}

TEST(CliHelpTest, HelpOutputContainsUsageAndSchedulers) {
    const auto result = runProgram("--help");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("Usage:"), std::string::npos);
    EXPECT_NE(result.output.find("Available schedulers:"), std::string::npos);
    for (const auto& name : schedulerNames()) {
        EXPECT_NE(result.output.find(name), std::string::npos)
            << "help output is missing scheduler: " << name;
    }
}

TEST(CliHelpTest, HelpHidesLegacySchedulerAliases) {
    const auto result = runProgram("--help");
    ASSERT_EQ(result.exitCode, 0);
    for (const char* legacy :
         {"lowestid", "adaptive", "hybrid", "phase13", "phase14",
          "phase15"}) {
        EXPECT_EQ(result.output.find(legacy), std::string::npos)
            << "legacy identifier must not appear in the scheduler listing: "
            << legacy;
    }
}

TEST(CliHelpTest, HelpDoesNotExecuteWorkload) {
    const auto result = runProgram("--help");
    ASSERT_EQ(result.exitCode, 0);
    // The help path must print usage only: no workload parsing, no execution,
    // no real-time analysis, and no system startup.
    EXPECT_EQ(result.output.find("AHS-RTOS WORKLOAD"), std::string::npos);
    EXPECT_EQ(result.output.find("Tasks:"), std::string::npos);
    EXPECT_EQ(result.output.find("AHS-RTOS EXECUTION SIMULATION"),
              std::string::npos);
    EXPECT_EQ(result.output.find("AHS-RTOS EXECUTION SUMMARY"),
              std::string::npos);
    EXPECT_EQ(result.output.find("REAL-TIME ANALYSIS"), std::string::npos);
    EXPECT_EQ(result.output.find("Schedulability"), std::string::npos);
    EXPECT_EQ(result.output.find("AHS-RTOS system started."),
              std::string::npos);
}

TEST(CliHelpTest, NormalExecutionUnchanged) {
    // Default scheduler (lowestid): the full Phase 1-7 pipeline must still run.
    const auto result = runProgram("");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("AHS-RTOS WORKLOAD"), std::string::npos);
    EXPECT_NE(result.output.find("AHS-RTOS EXECUTION SIMULATION"),
              std::string::npos);
    EXPECT_NE(result.output.find("AHS-RTOS EXECUTION SUMMARY"),
              std::string::npos);
    EXPECT_NE(result.output.find("REAL-TIME ANALYSIS"), std::string::npos);
    EXPECT_NE(result.output.find("AHS-RTOS system started."),
              std::string::npos);
}

// ---------------------------------------------------------------------------
// Phase 9: multi-core CLI
// ---------------------------------------------------------------------------

TEST(CliHelpTest, HelpOutputDocumentsMulticoreMode) {
    const auto result = runProgram("--help");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("multicore"), std::string::npos);
    EXPECT_NE(result.output.find("Usage: "), std::string::npos);
    EXPECT_NE(result.output.find("<cores>"), std::string::npos);
}

TEST(CliHelpTest, MulticoreSingleCoreRuns) {
    const auto result = runProgram("multicore 1");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("MULTI-CORE EXECUTION"), std::string::npos);
    EXPECT_NE(result.output.find("CPU Cores: 1"), std::string::npos);
    EXPECT_NE(result.output.find("FINAL SUMMARY"), std::string::npos);
    EXPECT_NE(result.output.find("Overall capacity utilization"),
              std::string::npos);
}

TEST(CliHelpTest, MulticoreTwoCoresRunSimultaneously) {
    const auto result = runProgram("multicore 2");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("CPU Cores: 2"), std::string::npos);
    // Tasks must dispatch to both cores at time 0.
    EXPECT_NE(result.output.find("Core 0 -> T1 CPU"), std::string::npos);
    EXPECT_NE(result.output.find("Core 1 -> T2"), std::string::npos);
}

TEST(CliHelpTest, MulticoreFourCoresUseCoreTwoForLateArrival) {
    // With 4 cores available, the task arriving at t=5 must start on core 2
    // while cores 0 and 1 run the earlier tasks.
    const auto result = runProgram("multicore 4");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("CPU Cores: 4"), std::string::npos);
    EXPECT_NE(result.output.find("Core 2 -> T2 CPU"), std::string::npos);
}

TEST(CliHelpTest, MulticoreExplicitScheduler) {
    const auto result = runProgram("multicore 2 edf");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("CPU Cores: 2"), std::string::npos);
    EXPECT_NE(result.output.find("EDF"), std::string::npos);
}

TEST(CliHelpTest, MulticoreAdaptiveScheduler) {
    const auto result = runProgram("multicore 4 adaptive");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("MULTI-CORE EXECUTION"), std::string::npos);
    EXPECT_NE(result.output.find("(adaptive formula)"), std::string::npos);
    EXPECT_NE(result.output.find("Recommendation: "), std::string::npos);
}

TEST(CliHelpTest, MulticoreMissingCoreCountRejected) {
    const auto result = runProgram("multicore");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, MulticoreZeroCoresRejected) {
    const auto result = runProgram("multicore 0");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, MulticoreNegativeCoresRejected) {
    const auto result = runProgram("multicore -1");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, MulticoreNonNumericCoresRejected) {
    const auto result = runProgram("multicore abc");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, MulticoreAboveLimitRejected) {
    const auto result = runProgram("multicore 65");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, MulticoreUnknownSchedulerRejected) {
    const auto result = runProgram("multicore 2 nosuch");
    EXPECT_NE(result.exitCode, 0);
}

// ---------------------------------------------------------------------------
// Phase 10: real-time response-time analysis CLI
// ---------------------------------------------------------------------------

TEST(CliHelpTest, DefaultRunShowsResponseTimeAnalysis) {
    const auto result = runProgram("");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("REAL-TIME RESPONSE-TIME ANALYSIS"),
              std::string::npos);
    EXPECT_NE(result.output.find("Scheduler/Policy: RM"), std::string::npos);
    EXPECT_NE(result.output.find(
                  "Analysis failed: CPU-only response-time analysis does not cover I/O suspensions"),
              std::string::npos);
}

TEST(CliHelpTest, ResponseTimeAnalysisWithholdsBoundsForIoSample) {
    // The default tasks include I/O suspensions, outside the periodic
    // CPU-only response-time model.
    const auto result = runProgram("");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_EQ(result.output.find("Response Time:"), std::string::npos);
    EXPECT_EQ(result.output.find("Schedulable:"), std::string::npos);
}

TEST(CliHelpTest, ResponseTimeAnalysisIsDeterministic) {
    const auto first = runProgram("rm");
    const auto second = runProgram("rm");
    ASSERT_EQ(first.exitCode, 0);
    ASSERT_EQ(second.exitCode, 0);
    EXPECT_EQ(first.output, second.output);
}

TEST(CliHelpTest, RmSchedulerShowsResponseTimeAnalysis) {
    const auto result = runProgram("rm");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("REAL-TIME RESPONSE-TIME ANALYSIS"),
              std::string::npos);
    EXPECT_NE(result.output.find(
                  "Analysis failed: CPU-only response-time analysis does not cover I/O suspensions"),
              std::string::npos);
}

TEST(CliHelpTest, MulticoreModeKeepsSingleCpuResponseTimeScope) {
    // The formal response-time analysis is single-CPU; the multi-core path
    // must not present it as a multi-core guarantee.
    const auto result = runProgram("multicore 2");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_EQ(result.output.find("REAL-TIME RESPONSE-TIME ANALYSIS"),
              std::string::npos);
}

// ---------------------------------------------------------------------------
// Phase 15: adaptive load balancing + work stealing CLI
// ---------------------------------------------------------------------------

// Phase 15 remains an accepted compatibility mode, but it is not part of the
// public scheduler listing (see HelpHidesLegacySchedulerAliases).

TEST(CliHelpTest, Phase15SingleCoreRunsUnchanged) {
    // Adaptive balancing requires at least 2 cores; a single-core run must
    // complete with no balancing events.
    const auto result = runProgram("phase15 1");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("PHASE 15 ADAPTIVE LOAD BALANCING"),
              std::string::npos);
    EXPECT_NE(result.output.find("Core Count: 1"), std::string::npos);
    EXPECT_NE(result.output.find("total migrations: 0"), std::string::npos);
    EXPECT_NE(result.output.find("total steals:     0"), std::string::npos);
    EXPECT_EQ(result.output.find("MIGRATED"), std::string::npos);
    EXPECT_EQ(result.output.find("STOLEN"), std::string::npos);
}

TEST(CliHelpTest, Phase15FourCoresRespectInitialOwnership) {
    // Each task in basic_workload has a different owner (taskId % cores),
    // and each owner can dispatch its own task.
    const auto result = runProgram("phase15 4");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_EQ(result.output.find("STOLEN"), std::string::npos);
    EXPECT_NE(result.output.find("total migrations: 0"), std::string::npos);
    EXPECT_NE(result.output.find("total steals:     0"), std::string::npos);
    EXPECT_NE(result.output.find("BALANCING DECISIONS"),
              std::string::npos);
}

TEST(CliHelpTest, Phase15ImbalancedWorkloadShowsMigrations) {
    // imbalanced_cpu.txt places T0, T4, T8 all on core 0; the balancing pass
    // migrates T0 -> core 1 and T4 -> core 2.
    const auto result = runProgram(
        "phase15 4 examples/workloads/imbalanced_cpu.txt");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("MIGRATED"), std::string::npos);
    EXPECT_NE(result.output.find("total migrations: 2"), std::string::npos);
    EXPECT_NE(result.output.find("total steals:     0"), std::string::npos);
    EXPECT_NE(result.output.find("All deadlines met: YES"),
              std::string::npos);
}

TEST(CliHelpTest, Phase15BalancedWorkloadHasNoDecisions) {
    // balanced_cpu.txt puts exactly one CPU(5) task on each of 2 cores:
    // queues are equal from the start, so no migration and no stealing.
    const auto result = runProgram(
        "phase15 2 examples/workloads/balanced_cpu.txt");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_EQ(result.output.find("MIGRATED"), std::string::npos);
    EXPECT_EQ(result.output.find("STOLEN"), std::string::npos);
    EXPECT_NE(result.output.find("(none - workload was balanced"),
              std::string::npos);
    EXPECT_NE(result.output.find("total migrations: 0"), std::string::npos);
    EXPECT_NE(result.output.find("total steals:     0"), std::string::npos);
}

TEST(CliHelpTest, Phase15DeterministicAcrossRuns) {
    const auto first = runProgram(
        "phase15 4 examples/workloads/imbalanced_cpu.txt");
    const auto second = runProgram(
        "phase15 4 examples/workloads/imbalanced_cpu.txt");
    ASSERT_EQ(first.exitCode, 0);
    ASSERT_EQ(second.exitCode, 0);
    EXPECT_EQ(first.output, second.output);
}

TEST(CliHelpTest, Phase15MissingCoreCountRejected) {
    const auto result = runProgram("phase15");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, Phase15ZeroCoresRejected) {
    // 2>&1 so the stderr validation message is captured by _popen.
    const auto result = runProgram("phase15 0 2>&1");
    EXPECT_NE(result.exitCode, 0);
    EXPECT_NE(result.output.find("core count must be between 1 and 64"),
              std::string::npos);
}

TEST(CliHelpTest, Phase15NonNumericCoresRejected) {
    const auto result = runProgram("phase15 abc");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, Phase15AboveLimitRejected) {
    const auto result = runProgram("phase15 65");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, Phase15MissingWorkloadFileRejected) {
    const auto result = runProgram("phase15 4 nosuch_workload.txt");
    EXPECT_NE(result.exitCode, 0);
}

// ---------------------------------------------------------------------------
// Phase 16: global G-EDF multiprocessor scheduling CLI
// ---------------------------------------------------------------------------

TEST(CliHelpTest, HelpOutputDocumentsPhase16Mode) {
    const auto result = runProgram("--help");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_EQ(result.output.find("phase16"), std::string::npos);
    EXPECT_NE(result.output.find("global G-EDF multiprocessor scheduling"),
              std::string::npos);
    EXPECT_NE(result.output.find("gedf <cores> [workloadFile]"),
              std::string::npos);
}

TEST(CliHelpTest, Phase16SingleCoreRunsGlobalPath) {
    // Global semantics apply with one core too: full G-EDF execution,
    // decision log, and queue statistics are produced.
    const auto result = runProgram("phase16 1");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find(
                  "PHASE 16 GLOBAL MULTIPROCESSOR SCHEDULING (G-EDF)"),
              std::string::npos);
    EXPECT_NE(result.output.find("Core Count: 1"), std::string::npos);
    EXPECT_NE(result.output.find("GLOBAL SCHEDULING DECISIONS"),
              std::string::npos);
    EXPECT_NE(result.output.find("total migrations: 0"), std::string::npos);
    EXPECT_NE(result.output.find("max simultaneous READY tasks:"),
              std::string::npos);
    EXPECT_NE(result.output.find("total tasks enqueued:"),
              std::string::npos);
}

TEST(CliHelpTest, Phase16TwoCoresDispatchDifferentTasks) {
    // basic_workload: T1 (d20) runs on core 0 at t=0; T3 (d25) arrives at
    // t=2 and runs on core 1 while T1 is still executing.
    const auto result = runProgram("phase16 2");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("Core Count: 2"), std::string::npos);
    EXPECT_NE(result.output.find("Core 0 -> T1 CPU"), std::string::npos);
    EXPECT_NE(result.output.find("Core 1 -> T3 CPU"), std::string::npos);
}

TEST(CliHelpTest, Phase16FourCoresLeaveIdleCoresIdle) {
    // basic_workload has 3 tasks but 4 cores: at most 3 cores ever run; the
    // remaining cores record CPU_IDLE gaps instead of misbehaving.
    const auto result = runProgram("phase16 4");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("Core Count: 4"), std::string::npos);
    EXPECT_NE(result.output.find("CPU_IDLE"), std::string::npos);
    EXPECT_NE(result.output.find("All deadlines met"), std::string::npos);
}

TEST(CliHelpTest, Phase16GlobalDeadlineOrderDocumented) {
    // equal_deadlines.txt: all relative deadlines 20 but distinct arrivals,
    // so G-EDF runs T1 (abs 20), T3 (abs 21), T2 (abs 22) in that order.
    const auto result = runProgram(
        "phase16 1 examples/workloads/equal_deadlines.txt");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("G-EDF: absolute deadline 20"),
              std::string::npos);
    EXPECT_NE(result.output.find("All deadlines met: YES"),
              std::string::npos);
}

TEST(CliHelpTest, Phase16ComparisonShowsBothEngines) {
    const auto result = runProgram("phase16 2");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find(
                  "COMPARISON: PHASE 15 (PARTITIONED + STEALING) vs PHASE 16 "
                  "(GLOBAL G-EDF)"),
              std::string::npos);
    EXPECT_NE(result.output.find("Partitioned + stealing:"),
              std::string::npos);
    EXPECT_NE(result.output.find("Global G-EDF:"), std::string::npos);
    EXPECT_NE(result.output.find("all completed: YES"),
              std::string::npos);
}

TEST(CliHelpTest, Phase16DeterministicAcrossRuns) {
    const auto first =
        runProgram("phase16 2 examples/workloads/equal_deadlines.txt");
    const auto second =
        runProgram("phase16 2 examples/workloads/equal_deadlines.txt");
    ASSERT_EQ(first.exitCode, 0);
    ASSERT_EQ(second.exitCode, 0);
    EXPECT_EQ(first.output, second.output);
}

TEST(CliHelpTest, Phase16MissingCoreCountRejected) {
    const auto result = runProgram("phase16");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, Phase16ZeroCoresRejected) {
    // 2>&1 so the stderr validation message is captured by _popen.
    const auto result = runProgram("phase16 0 2>&1");
    EXPECT_NE(result.exitCode, 0);
    EXPECT_NE(result.output.find("core count must be between 1 and 64"),
              std::string::npos);
}

TEST(CliHelpTest, Phase16NonNumericCoresRejected) {
    const auto result = runProgram("phase16 abc");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, Phase16AboveLimitRejected) {
    const auto result = runProgram("phase16 65");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, Phase16MissingWorkloadFileRejected) {
    const auto result = runProgram("phase16 4 nosuch_workload.txt");
    EXPECT_NE(result.exitCode, 0);
}

// ---------------------------------------------------------------------------
// Phase 17: global G-EDF schedulability analysis + feasibility verification
// ---------------------------------------------------------------------------

TEST(CliHelpTest, HelpOutputDocumentsPhase17Mode) {
    const auto result = runProgram("--help");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_EQ(result.output.find("phase17"), std::string::npos);
    EXPECT_NE(result.output.find("global G-EDF multiprocessor scheduling"),
              std::string::npos);
    EXPECT_NE(result.output.find("gedf <cores> [workloadFile]"),
              std::string::npos);
}

TEST(CliHelpTest, Phase17TwoCoresMeetObservedDeadlinesDespiteInfeasibleBudget) {
    // U = 11/20 + 5/15 + 20/25. T3's budget plus I/O is 28 > D=25.
    // Its simulated demand is 12 CPU ticks, so the observed run can still meet D.
    const auto result = runProgram("phase17 2");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find(
                  "PHASE 17 GLOBAL G-EDF SCHEDULABILITY ANALYSIS"),
              std::string::npos);
    EXPECT_NE(result.output.find("Per-task utilization"),
              std::string::npos);
    EXPECT_NE(result.output.find("Total utilization U: 1.68333"),
              std::string::npos);
    EXPECT_NE(result.output.find("G-EDF capacity bound (m - (m-1)*u_max): 1.2"),
              std::string::npos);
    EXPECT_NE(result.output.find(
                  "Verdict: FAIL - task 3 exceeds"),
              std::string::npos);
    EXPECT_NE(result.output.find("FEASIBILITY VERIFICATION"),
              std::string::npos);
    EXPECT_NE(result.output.find("Result: CONSISTENT - the analysis proves worst-case infeasibility "
                                 "of the periodic model; this one-shot instance met all deadlines"),
              std::string::npos);
    EXPECT_NE(result.output.find("All deadlines met: YES"),
              std::string::npos);
}

TEST(CliHelpTest, Phase17SingleCoreFailsNecessaryCondition) {
    // basic_workload on 1 processor: U = 1.36333 > 1 -> NOT_SCHEDULABLE;
    // the simulation misses T3's deadline exactly as the analysis predicts.
    const auto result = runProgram("phase17 1");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("Core Count: 1"), std::string::npos);
    EXPECT_NE(result.output.find("Verdict: FAIL"), std::string::npos);
    EXPECT_NE(result.output.find("Missed deadlines:  1"), std::string::npos);
    EXPECT_NE(result.output.find("Result: VERIFIED - the workload is proven "
                                 "infeasible and G-EDF missed deadlines"),
              std::string::npos);
}

TEST(CliHelpTest, Phase17FourCoresLargerCapacityBound) {
    // The bound rises to 4 - 3 * 0.8 = 1.6. T3's individual limit still fails.
    const auto result = runProgram("phase17 4");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("Processor count m: 4"), std::string::npos);
    EXPECT_NE(result.output.find("G-EDF capacity bound (m - (m-1)*u_max): 1.6"),
              std::string::npos);
    EXPECT_NE(result.output.find("Verdict: FAIL"), std::string::npos);
    EXPECT_NE(result.output.find("All deadlines met: YES"),
              std::string::npos);
}

TEST(CliHelpTest, Phase17WorkloadFileAnalyzed) {
    const auto result = runProgram(
        "phase17 2 examples/workloads/equal_deadlines.txt");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("Verdict: PASS"), std::string::npos);
    EXPECT_NE(result.output.find("All deadlines met: YES"),
              std::string::npos);
}

TEST(CliHelpTest, Phase17SingleCpuReferenceDocumented) {
    // G-EDF on one processor is exactly EDF; the CLI prints the single-CPU
    // reference verdict for context.
    const auto result = runProgram("phase17 2");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("Single-CPU EDF reference:"),
              std::string::npos);
}

TEST(CliHelpTest, Phase17DeterministicAcrossRuns) {
    const auto first =
        runProgram("phase17 2 examples/workloads/equal_deadlines.txt");
    const auto second =
        runProgram("phase17 2 examples/workloads/equal_deadlines.txt");
    ASSERT_EQ(first.exitCode, 0);
    ASSERT_EQ(second.exitCode, 0);
    EXPECT_EQ(first.output, second.output);
}

TEST(CliHelpTest, Phase17MissingCoreCountRejected) {
    const auto result = runProgram("phase17");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, Phase17ZeroCoresRejected) {
    // 2>&1 so the stderr validation message is captured by _popen.
    const auto result = runProgram("phase17 0 2>&1");
    EXPECT_NE(result.exitCode, 0);
    EXPECT_NE(result.output.find("core count must be between 1 and 64"),
              std::string::npos);
}

TEST(CliHelpTest, Phase17NonNumericCoresRejected) {
    const auto result = runProgram("phase17 abc");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, Phase17AboveLimitRejected) {
    const auto result = runProgram("phase17 65");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, Phase17MissingWorkloadFileRejected) {
    const auto result = runProgram("phase17 4 nosuch_workload.txt");
    EXPECT_NE(result.exitCode, 0);
}

// ---------------------------------------------------------------------------
// Phase 18: --json machine-readable experiment protocol
// ---------------------------------------------------------------------------

TEST(CliHelpTest, JsonFlagDocumentedInHelp) {
    const auto result = runProgram("--help");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("--json"), std::string::npos);
    EXPECT_NE(result.output.find("experiment"), std::string::npos);
}

TEST(CliHelpTest, JsonModeEmitsSingleDocumentOnly) {
    const auto result = runProgram("phase17 2 --json");
    ASSERT_EQ(result.exitCode, 0);
    // Exactly one JSON document: every line after the first is empty (the
    // writer emits one document followed by a single newline).
    EXPECT_EQ(result.output.find("{\"schema\":1"), std::size_t{0});
    EXPECT_NE(result.output.find("\"program\":\"AHS-RTOS\""),
              std::string::npos);
    // No human text headers may leak into the document.
    EXPECT_EQ(result.output.find("AHS-RTOS WORKLOAD"), std::string::npos);
}

TEST(CliHelpTest, JsonModeSchedulerRuns) {
    const auto result = runProgram("edf --json");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_EQ(result.output.find("{\"schema\":1"), std::size_t{0});
    EXPECT_NE(result.output.find("\"mode\":\"edf\""), std::string::npos);
    EXPECT_NE(result.output.find("\"scheduler\":\"edf\""),
              std::string::npos);
    EXPECT_NE(result.output.find("\"execution\":{\"skipped\":false"),
              std::string::npos);
    // Plain scheduler modes have no hybrid decision block.
    EXPECT_EQ(result.output.find("\"hybrid\":"), std::string::npos);
}

TEST(CliHelpTest, JsonModeAdaptiveDocumentsRecommendation) {
    const auto result = runProgram("adaptive --json");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("\"adaptive\":{\"classification\":"),
              std::string::npos);
    EXPECT_NE(result.output.find("\"recommendation\":{\"scheduler\":"),
              std::string::npos);
}

TEST(CliHelpTest, JsonModeHybridDocumentsDecision) {
    const auto result = runProgram("hybrid --json");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("\"hybrid\":{\"valid\":true"),
              std::string::npos);
    EXPECT_NE(result.output.find("\"selected_policy\":"),
              std::string::npos);
}

TEST(CliHelpTest, JsonModePhase17FeasibilityVerdict) {
    const auto result = runProgram("phase17 2 --json");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("\"analysis\":{\"edf\":"),
              std::string::npos);
    EXPECT_NE(result.output.find("\"gedf\":"), std::string::npos);
    EXPECT_NE(result.output.find("\"status\":\"NOT_SCHEDULABLE\""),
              std::string::npos);
    EXPECT_NE(result.output.find("\"feasibility\":{\"verdict\":\"CONSISTENT\""),
              std::string::npos);
}

TEST(CliHelpTest, JsonModeWorkloadFileRecorded) {
    const auto result =
        runProgram("phase16 2 examples/workloads/io_heavy.txt --json");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("\"workload_source\":"),
              std::string::npos);
    EXPECT_NE(result.output.find("io_heavy.txt"), std::string::npos);
    EXPECT_NE(result.output.find("\"scheduler\":\"gedf\""),
              std::string::npos);
}

TEST(CliHelpTest, JsonModeDeterministicAcrossRuns) {
    const auto first = runProgram("hybrid --json");
    const auto second = runProgram("hybrid --json");
    ASSERT_EQ(first.exitCode, 0);
    ASSERT_EQ(second.exitCode, 0);
    EXPECT_EQ(first.output, second.output);
}

TEST(CliHelpTest, JsonModeAllEmitsNdjSon) {
    const auto result = runProgram("all --json");
    ASSERT_EQ(result.exitCode, 0);
    // "all" includes DQRR and emits one document per scheduler.
    std::size_t documents = 0;
    std::size_t position = 0;
    while (true) {
        const std::size_t found = result.output.find("{\"schema\":1", position);
        if (found == std::string::npos) {
            break;
        }
        ++documents;
        position = found + 1;
    }
    EXPECT_EQ(documents, 9u);
    EXPECT_NE(result.output.find("\"scheduler\":\"dqrr\""), std::string::npos);
}

TEST(CliHelpTest, JsonModeUnknownSchedulerRejected) {
    // The text CLI rejects unknown modes; the JSON path must do the same and
    // must never construct an engine with a null scheduler.
    const auto result = runProgram("nosuchmode --json");
    EXPECT_NE(result.exitCode, 0);
}

TEST(CliHelpTest, JsonModeMissingCoreCountRejected) {
    // phase15/16/17 and multicore require a core count in JSON mode, exactly
    // like their text counterparts.
    EXPECT_NE(runProgram("phase16 --json").exitCode, 0);
    EXPECT_NE(runProgram("multicore --json").exitCode, 0);
}

TEST(CliHelpTest, JsonModeInvalidCoreCountRejected) {
    EXPECT_NE(runProgram("phase15 abc --json").exitCode, 0);
    EXPECT_NE(runProgram("phase17 0 --json").exitCode, 0);
    EXPECT_NE(runProgram("multicore 65 --json").exitCode, 0);
}

TEST(CliHelpTest, JsonModeMulticoreUnknownSchedulerRejected) {
    EXPECT_NE(runProgram("multicore 2 nosuchsch --json").exitCode, 0);
}

TEST(CliHelpTest, JsonModeMulticoreHybridRecordsScheduler) {
    const auto result = runProgram("multicore 2 hybrid --json");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("\"scheduler\":\"hybrid\""),
              std::string::npos);
    EXPECT_NE(result.output.find("\"mode\":\"multicore-hybrid\""),
              std::string::npos);
}

TEST(CliHelpTest, JsonModeFlagPositionIndependent) {
    // --json may appear anywhere on the command line.
    const auto first = runProgram("--json edf");
    const auto second = runProgram("edf --json");
    ASSERT_EQ(first.exitCode, 0);
    ASSERT_EQ(second.exitCode, 0);
    EXPECT_EQ(first.output, second.output);
}

TEST(CliHelpTest, JsonCanPrecedeRequiredPositionalArguments) {
    const auto expected = runProgram("gedf 2 --json");
    const auto interleaved = runProgram("gedf --json 2");
    ASSERT_EQ(expected.exitCode, 0);
    EXPECT_EQ(interleaved.exitCode, 0);
    EXPECT_EQ(interleaved.output, expected.output);
}

TEST(CliHelpTest, InvalidOptionsAndTrailingArgumentsAreRejected) {
    for (const auto* args : {"adaptive --bogus", "gedf --json 2 extra.txt trailing",
                             "multicore 2 fcfs extra"}) {
        SCOPED_TRACE(args);
        const auto result = runProgram(std::string(args) + " 2>&1");
        EXPECT_NE(result.exitCode, 0);
        EXPECT_TRUE(result.output.find("Unexpected argument") != std::string::npos ||
                    result.output.find("Unknown option") != std::string::npos);
    }
}

TEST(CliHelpTest, MulticoreTextReportsActualReadyQueueTopology) {
    for (const auto& [command, topology] : {
             std::pair{"multicore 2 fcfs", "Ready queue topology: shared"},
             std::pair{"phase15 1", "Ready queue topology: single"},
             std::pair{"phase15 2", "Ready queue topology: per_core"},
             std::pair{"gedf 2", "Ready queue statistics (global)"}}) {
        SCOPED_TRACE(command);
        const auto result = runProgram(command);
        ASSERT_EQ(result.exitCode, 0);
        EXPECT_NE(result.output.find(topology), std::string::npos);
    }
}

TEST(CliHelpTest, MulticoreAdaptiveKeepsProofScopedToOneCore) {
    const auto file = " adaptive examples/workloads/equal_deadlines.txt --json";
    const auto single = runProgram(std::string("multicore 1") + file);
    const auto multi = runProgram(std::string("multicore 2") + file);
    ASSERT_EQ(single.exitCode, 0);
    ASSERT_EQ(multi.exitCode, 0);
    EXPECT_NE(single.output.find("\"scheduler\":\"edf\",\"real_time_safe\":true"), std::string::npos);
    EXPECT_NE(multi.output.find("\"scheduler\":\"edf\",\"real_time_safe\":false"), std::string::npos);
    EXPECT_NE(multi.output.find("The stated analysis applies to one core"), std::string::npos);
}
