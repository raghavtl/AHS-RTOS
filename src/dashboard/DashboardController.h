#pragma once

#include <string>
#include <memory>
#include "DashboardDataProvider.h"
#include "src/api/ApiJson.h"

namespace ahs::dashboard {

class DashboardController {
public:
    DashboardController();
    ~DashboardController();

    // Handle request for recent experiments list
    std::string handleListExperiments(int limit = 20) const;

    // Handle request for single experiment details
    std::string handleGetExperiment(const std::string& id) const;

    // Handle comparison request
    std::string handleComparison(const std::vector<std::string>& ids) const;

    // Handle statistics request
    std::string handleStatistics() const;

    // Handle scheduler stats
    std::string handleSchedulerStats() const;

    // Handle filter by scheduler
    std::string handleFilterByScheduler(const std::string& scheduler, int limit = 20) const;

    // Handle timeline data
    std::string handleTimeline(int days = 7) const;

private:
    std::unique_ptr<DashboardDataProvider> provider_;

    std::string experimentSummaryToJson(const ExperimentSummary& summary) const;
    std::string statisticsToJson(const DashboardStatistics& stats) const;
    std::string comparisonToJson(const std::vector<SchedulerComparison>& comparisons) const;
};

} // namespace ahs::dashboard
