#pragma once

#include <vector>
#include <string>
#include <optional>
#include <memory>

namespace ahs::dashboard {

struct ExperimentSummary {
    std::string id;
    std::string schedulerName;
    int taskCount;
    int totalTime;
    double utilization;
    double missedDeadlineRate;
    std::string createdAt;
};

struct SchedulerComparison {
    std::string schedulerName;
    int totalTime;
    double utilization;
    int missedDeadlines;
    double avgResponseTime;
};

struct DashboardStatistics {
    int totalExperiments;
    int totalTasks;
    int totalSchedulers;
    double avgUtilization;
    double avgMissedDeadlineRate;
    std::string lastExperimentTime;
};

class DashboardDataProvider {
public:
    DashboardDataProvider();
    ~DashboardDataProvider();

    // Get list of recent experiments
    std::vector<ExperimentSummary> getRecentExperiments(int limit = 20) const;

    // Get single experiment details
    std::optional<std::string> getExperimentDetail(const std::string& id) const;

    // Get comparison data for multiple experiments
    std::vector<SchedulerComparison> getComparison(const std::vector<std::string>& ids) const;

    // Get overall platform statistics
    DashboardStatistics getStatistics() const;

    // Get per-scheduler statistics
    std::vector<SchedulerComparison> getSchedulerStats() const;

    // Search experiments by scheduler
    std::vector<ExperimentSummary> getExperimentsByScheduler(const std::string& scheduler, int limit = 20) const;

    // Get experiment timeline data
    std::string getTimelineData(int days = 7) const;

private:
    std::vector<ExperimentSummary> loadExperiments() const;
    DashboardStatistics calculateStatistics(const std::vector<ExperimentSummary>& experiments) const;
};

} // namespace ahs::dashboard
