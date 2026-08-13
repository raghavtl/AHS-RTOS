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
