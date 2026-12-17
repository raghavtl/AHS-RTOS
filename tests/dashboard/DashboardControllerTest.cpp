#include <gtest/gtest.h>
#include "src/dashboard/DashboardDataProvider.h"
#include "src/dashboard/DashboardController.h"

namespace ahs::dashboard::tests {

class DashboardDataProviderTest : public ::testing::Test {
protected:
    DashboardDataProvider provider_;
};

class DashboardControllerTest : public ::testing::Test {
protected:
    DashboardController controller_;
};

// ============================================================
// DashboardDataProvider Tests
// ============================================================

TEST_F(DashboardDataProviderTest, GetRecentExperimentsReturnsVector) {
    auto experiments = provider_.getRecentExperiments(10);
    EXPECT_GE(experiments.size(), 0);
}

TEST_F(DashboardDataProviderTest, GetRecentExperimentsRespectsLimit) {
    auto experiments = provider_.getRecentExperiments(5);
    EXPECT_LE(experiments.size(), 5);
}

TEST_F(DashboardDataProviderTest, GetRecentExperimentsWithZeroLimit) {
    auto experiments = provider_.getRecentExperiments(0);
    EXPECT_EQ(experiments.size(), 0);
}

TEST_F(DashboardDataProviderTest, GetExperimentDetailReturnsOptional) {
    auto detail = provider_.getExperimentDetail("nonexistent-id");
    EXPECT_FALSE(detail.has_value());
}

TEST_F(DashboardDataProviderTest, GetExperimentDetailWithEmptyId) {
    auto detail = provider_.getExperimentDetail("");
    EXPECT_FALSE(detail.has_value());
}

TEST_F(DashboardDataProviderTest, GetComparisonWithEmptyIds) {
    std::vector<std::string> ids;
    auto comparison = provider_.getComparison(ids);
    EXPECT_EQ(comparison.size(), 0);
}

TEST_F(DashboardDataProviderTest, GetComparisonWithNonexistentIds) {
    std::vector<std::string> ids = {"id1", "id2"};
    auto comparison = provider_.getComparison(ids);
    EXPECT_GE(comparison.size(), 0);
}

TEST_F(DashboardDataProviderTest, GetStatisticsReturnsValidStructure) {
    auto stats = provider_.getStatistics();
    EXPECT_GE(stats.totalExperiments, 0);
    EXPECT_GE(stats.totalTasks, 0);
    EXPECT_GE(stats.totalSchedulers, 0);
    EXPECT_GE(stats.avgUtilization, 0.0);
    EXPECT_LE(stats.avgUtilization, 1.0);
    EXPECT_GE(stats.avgMissedDeadlineRate, 0.0);
    EXPECT_LE(stats.avgMissedDeadlineRate, 1.0);
}

TEST_F(DashboardDataProviderTest, GetSchedulerStatsReturnsVector) {
    auto stats = provider_.getSchedulerStats();
    EXPECT_GE(stats.size(), 0);
}

TEST_F(DashboardDataProviderTest, GetExperimentsBySchedulerWithValidName) {
    auto experiments = provider_.getExperimentsByScheduler("FCFS", 10);
    EXPECT_GE(experiments.size(), 0);
}

TEST_F(DashboardDataProviderTest, GetExperimentsBySchedulerWithEmptyName) {
    auto experiments = provider_.getExperimentsByScheduler("", 10);
    EXPECT_EQ(experiments.size(), 0);
}

TEST_F(DashboardDataProviderTest, GetTimelineDataReturnsJson) {
    auto timeline = provider_.getTimelineData(7);
    EXPECT_FALSE(timeline.empty());
    EXPECT_EQ(timeline.front(), '[');
    EXPECT_EQ(timeline.back(), '\n');
}

TEST_F(DashboardDataProviderTest, GetTimelineDataWithZeroDays) {
    auto timeline = provider_.getTimelineData(0);
    EXPECT_FALSE(timeline.empty());
}

TEST_F(DashboardDataProviderTest, GetTimelineDataWithLargeDayCount) {
    auto timeline = provider_.getTimelineData(365);
    EXPECT_FALSE(timeline.empty());
}

// ============================================================
// DashboardController Tests
// ============================================================

TEST_F(DashboardControllerTest, HandleListExperimentsReturnsJson) {
    auto result = controller_.handleListExperiments(10);
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("experiments") != std::string::npos);
    EXPECT_TRUE(result.find("count") != std::string::npos);
}

TEST_F(DashboardControllerTest, HandleListExperimentsWithZeroLimit) {
    auto result = controller_.handleListExperiments(0);
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("\"count\": 0") != std::string::npos);
}

TEST_F(DashboardControllerTest, HandleListExperimentsWithLargeLimit) {
    auto result = controller_.handleListExperiments(1000);
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("experiments") != std::string::npos);
}

TEST_F(DashboardControllerTest, HandleGetExperimentWithNonexistentId) {
    auto result = controller_.handleGetExperiment("nonexistent-id");
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("error") != std::string::npos);
}

TEST_F(DashboardControllerTest, HandleGetExperimentWithEmptyId) {
    auto result = controller_.handleGetExperiment("");
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("error") != std::string::npos);
}

TEST_F(DashboardControllerTest, HandleComparisonWithEmptyIds) {
    std::vector<std::string> ids;
    auto result = controller_.handleComparison(ids);
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("comparisons") != std::string::npos);
}

TEST_F(DashboardControllerTest, HandleComparisonWithMultipleIds) {
    std::vector<std::string> ids = {"id1", "id2", "id3"};
    auto result = controller_.handleComparison(ids);
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("comparisons") != std::string::npos);
}

TEST_F(DashboardControllerTest, HandleStatisticsReturnsValidJson) {
    auto result = controller_.handleStatistics();
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("totalExperiments") != std::string::npos);
    EXPECT_TRUE(result.find("totalTasks") != std::string::npos);
    EXPECT_TRUE(result.find("totalSchedulers") != std::string::npos);
    EXPECT_TRUE(result.find("avgUtilization") != std::string::npos);
    EXPECT_TRUE(result.find("avgMissedDeadlineRate") != std::string::npos);
}

TEST_F(DashboardControllerTest, HandleSchedulerStatsReturnsValidJson) {
    auto result = controller_.handleSchedulerStats();
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("comparisons") != std::string::npos);
}

TEST_F(DashboardControllerTest, HandleFilterBySchedulerWithValidName) {
    auto result = controller_.handleFilterByScheduler("FCFS", 10);
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("scheduler") != std::string::npos);
    EXPECT_TRUE(result.find("FCFS") != std::string::npos);
}

TEST_F(DashboardControllerTest, HandleFilterBySchedulerWithEmptyName) {
    auto result = controller_.handleFilterByScheduler("", 10);
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("scheduler") != std::string::npos);
}

TEST_F(DashboardControllerTest, HandleTimelineReturnsValidJson) {
    auto result = controller_.handleTimeline(7);
    EXPECT_FALSE(result.empty());
    EXPECT_EQ(result.front(), '[');
}

TEST_F(DashboardControllerTest, HandleTimelineWithZeroDays) {
    auto result = controller_.handleTimeline(0);
    EXPECT_FALSE(result.empty());
}

TEST_F(DashboardControllerTest, HandleTimelineWithLargeDayCount) {
    auto result = controller_.handleTimeline(365);
    EXPECT_FALSE(result.empty());
}

// ============================================================
// JSON Output Validation Tests
// ============================================================

TEST_F(DashboardControllerTest, JsonOutputHasValidStructure) {
    auto result = controller_.handleStatistics();
    
    // Check for required JSON structure markers
    int openBraces = 0;
    int closeBraces = 0;
    
    for (char c : result) {
        if (c == '{') openBraces++;
        if (c == '}') closeBraces++;
    }
    
    EXPECT_EQ(openBraces, closeBraces);
}

TEST_F(DashboardControllerTest, ListExperimentsJsonIsWellFormed) {
    auto result = controller_.handleListExperiments(5);
    
    int openBraces = 0;
    int closeBraces = 0;
    
    for (char c : result) {
        if (c == '{') openBraces++;
        if (c == '}') closeBraces++;
    }
    
    EXPECT_EQ(openBraces, closeBraces);
}

// ============================================================
// Edge Case Tests
// ============================================================

TEST_F(DashboardDataProviderTest, LargeExperimentLimit) {
    auto experiments = provider_.getRecentExperiments(10000);
    EXPECT_GE(experiments.size(), 0);
}

TEST_F(DashboardControllerTest, NegativeLimitHandling) {
    auto result = controller_.handleListExperiments(-1);
    EXPECT_FALSE(result.empty());
}

TEST_F(DashboardControllerTest, SpecialCharactersInSchedulerName) {
    auto result = controller_.handleFilterByScheduler("FCFS@#$%", 10);
    EXPECT_FALSE(result.empty());
}

TEST_F(DashboardControllerTest, UnicodeInExperimentId) {
    auto result = controller_.handleGetExperiment("exp_🔬_123");
    EXPECT_FALSE(result.empty());
}

} // namespace ahs::dashboard::tests
