#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include "src/workload/WorkloadParser.h"

using namespace ahs;

static std::string writeTempFile(const std::string& name, const std::string& content) {
    const auto path = std::filesystem::temp_directory_path() / name;
    std::ofstream out(path);
    out << content;
    out.close();
    return path.string();
}

TEST(WorkloadParserTest, FileNotFound) {
    WorkloadParser parser("nonexistent_workload.txt");
    auto workload = parser.parse();
    EXPECT_FALSE(parser.succeeded());
    EXPECT_EQ(workload.taskCount(), 0u);
}

TEST(WorkloadParserTest, EmptyWorkload) {
    auto path = writeTempFile("empty_workload.txt", "\n\n");
    WorkloadParser parser(path);
    auto workload = parser.parse();
    EXPECT_FALSE(parser.succeeded());
    EXPECT_EQ(workload.taskCount(), 0u);
}

TEST(WorkloadParserTest, ValidWorkload) {
    auto path = writeTempFile("valid_workload.txt", R"(
TASK 1
arrival=0
priority=2
deadline=20
period=20
wcet=11
phases=CPU:8,IO:4,CPU:3

TASK 2
arrival=5
priority=1
deadline=15
period=15
wcet=5
phases=CPU:5
)");
    WorkloadParser parser(path);
    auto workload = parser.parse();
    EXPECT_TRUE(parser.succeeded());
    EXPECT_EQ(workload.taskCount(), 2u);
    EXPECT_EQ(workload[0].getId(), 1);
    EXPECT_EQ(workload[0].getArrivalTime(), 0);
    EXPECT_EQ(workload[0].getPriority(), 2);
    EXPECT_EQ(workload[0].getDeadline(), 20);
    EXPECT_EQ(workload[0].getPeriod(), 20);
    EXPECT_EQ(workload[0].getWcet(), 11);
    EXPECT_EQ(workload[0].getPhases().size(), 3u);
    EXPECT_EQ(workload[0].getPhases()[0].type, PhaseType::CPU);
    EXPECT_EQ(workload[0].getPhases()[1].type, PhaseType::IO);
    EXPECT_EQ(workload[0].getPhases()[2].type, PhaseType::CPU);
    EXPECT_EQ(workload[0].getPhases()[0].duration, 8);
}

TEST(WorkloadParserTest, DuplicateTaskId) {
    auto path = writeTempFile("duplicate_id.txt", R"(
TASK 1
arrival=0
priority=1
deadline=10
period=10
wcet=5
phases=CPU:5

TASK 1
arrival=2
priority=2
deadline=15
period=15
wcet=6
phases=CPU:6
)");
    WorkloadParser parser(path);
    auto workload = parser.parse();
    EXPECT_FALSE(parser.succeeded());
    EXPECT_EQ(workload.taskCount(), 0u);
}

TEST(WorkloadParserTest, InvalidPhaseType) {
    auto path = writeTempFile("invalid_phase_type.txt", R"(
TASK 1
arrival=0
priority=2
deadline=20
period=20
wcet=10
phases=CPU:5,IOO:3
)");
    WorkloadParser parser(path);
    auto workload = parser.parse();
    EXPECT_FALSE(parser.succeeded());
    EXPECT_EQ(workload.taskCount(), 0u);
}

TEST(WorkloadParserTest, InvalidPhaseDuration) {
    auto path = writeTempFile("invalid_phase_duration.txt", R"(
TASK 1
arrival=0
priority=2
deadline=20
period=20
wcet=10
phases=CPU:5,IO:-3
)");
    WorkloadParser parser(path);
    auto workload = parser.parse();
    EXPECT_FALSE(parser.succeeded());
}

TEST(WorkloadParserTest, MissingField) {
    auto path = writeTempFile("missing_field.txt", R"(
TASK 1
arrival=0
priority=2
period=20
wcet=10
phases=CPU:5
)");
    WorkloadParser parser(path);
    auto workload = parser.parse();
    EXPECT_FALSE(parser.succeeded());
}

TEST(WorkloadParserTest, MalformedInput) {
    auto path = writeTempFile("malformed_input.txt", R"(
TASK 1
arrival0
priority=2
deadline=20
period=20
wcet=10
phases=CPU:5
)");
    WorkloadParser parser(path);
    auto workload = parser.parse();
    EXPECT_FALSE(parser.succeeded());
}
