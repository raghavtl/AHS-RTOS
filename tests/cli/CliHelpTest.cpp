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
        "call \"" + std::string(AHS_RTOS_BINARY) + "\" " + args;

    FILE* pipe = _popen(command.c_str(), "r");
    CommandResult result;
    if (pipe == nullptr) {
        result.exitCode = -1;
        return result;
    }

    char buffer[4096];
    while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
        result.output += buffer;
    }
    result.exitCode = _pclose(pipe);
    return result;
}

const std::vector<std::string>& schedulerNames() {
    static const std::vector<std::string> names = {
        "lowestid", "fcfs", "sjf", "priority", "rr", "rr4", "edf", "rm", "all"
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
    EXPECT_NE(result.output.find("(adaptive)"), std::string::npos);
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
    EXPECT_NE(result.output.find("Response Time:"), std::string::npos);
    EXPECT_NE(result.output.find("Status: SCHEDULABLE"), std::string::npos);
    EXPECT_NE(result.output.find("Overall:"), std::string::npos);
    EXPECT_NE(result.output.find("Schedulable:"), std::string::npos);
}

TEST(CliHelpTest, ResponseTimeAnalysisUsesHandComputedValues) {
    // Cross-check the executable's output against the independent manual
    // calculation for the sample workload (RM order T2, T1, T3):
    //   T2: C=5                         -> R2 = 5   <= 15  schedulable
    //   T1: C=11, hp={T2}               -> R1(0) = 21  >  20  miss
    //   T3: C=12, hp={T2,T1}            -> R3(0) = 28  >  25  miss
    // Unschedulable tasks are reported without a bound (the worst-case
    // response time is unbounded), with their failure reason instead.
    const auto result = runProgram("");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find("Response Time: 5"), std::string::npos);
    EXPECT_NE(result.output.find("Status: NOT SCHEDULABLE"),
              std::string::npos);
    EXPECT_NE(result.output.find("Schedulable: NO"), std::string::npos);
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
    EXPECT_NE(result.output.find("Schedulable: NO"), std::string::npos);
}

TEST(CliHelpTest, MulticoreModeKeepsSingleCpuResponseTimeScope) {
    // The formal response-time analysis is single-CPU; the multi-core path
    // must not present it as a multi-core guarantee.
    const auto result = runProgram("multicore 2");
    ASSERT_EQ(result.exitCode, 0);
    EXPECT_EQ(result.output.find("REAL-TIME RESPONSE-TIME ANALYSIS"),
              std::string::npos);
}
