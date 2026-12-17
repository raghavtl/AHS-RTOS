#include "DashboardController.h"
#include <sstream>
#include <iomanip>

namespace ahs::dashboard {

DashboardController::DashboardController()
    : provider_(std::make_unique<DashboardDataProvider>()) {}

DashboardController::~DashboardController() = default;

std::string DashboardController::handleListExperiments(int limit) const {
    auto experiments = provider_->getRecentExperiments(limit);
    
    std::stringstream ss;
    ss << "{\n";
    ss << "  \"experiments\": [\n";
    
    for (size_t i = 0; i < experiments.size(); ++i) {
        ss << "    " << experimentSummaryToJson(experiments[i]);
        if (i < experiments.size() - 1) ss << ",";
        ss << "\n";
    }
    
    ss << "  ],\n";
    ss << "  \"count\": " << experiments.size() << "\n";
    ss << "}\n";
    
    return ss.str();
}

std::string DashboardController::handleGetExperiment(const std::string& id) const {
    auto detail = provider_->getExperimentDetail(id);
    
    if (!detail.has_value()) {
        return "{\n  \"error\": \"Experiment not found\",\n  \"id\": \"" + id + "\"\n}\n";
    }
    
    return detail.value();
}

std::string DashboardController::handleComparison(const std::vector<std::string>& ids) const {
    auto comparisons = provider_->getComparison(ids);
    return comparisonToJson(comparisons);
}

std::string DashboardController::handleStatistics() const {
    auto stats = provider_->getStatistics();
    return statisticsToJson(stats);
}

std::string DashboardController::handleSchedulerStats() const {
    auto stats = provider_->getSchedulerStats();
    return comparisonToJson(stats);
}

std::string DashboardController::handleFilterByScheduler(const std::string& scheduler, int limit) const {
    auto experiments = provider_->getExperimentsByScheduler(scheduler, limit);
    
    std::stringstream ss;
    ss << "{\n";
    ss << "  \"scheduler\": \"" << scheduler << "\",\n";
    ss << "  \"experiments\": [\n";
    
    for (size_t i = 0; i < experiments.size(); ++i) {
        ss << "    " << experimentSummaryToJson(experiments[i]);
        if (i < experiments.size() - 1) ss << ",";
        ss << "\n";
    }
    
    ss << "  ],\n";
    ss << "  \"count\": " << experiments.size() << "\n";
    ss << "}\n";
    
    return ss.str();
}

std::string DashboardController::handleTimeline(int days) const {
    return provider_->getTimelineData(days);
}

std::string DashboardController::experimentSummaryToJson(const ExperimentSummary& summary) const {
    std::stringstream ss;
    ss << std::fixed << std::setprecision(4);
    ss << "{\n";
    ss << "      \"id\": \"" << summary.id << "\",\n";
    ss << "      \"schedulerName\": \"" << summary.schedulerName << "\",\n";
    ss << "      \"taskCount\": " << summary.taskCount << ",\n";
    ss << "      \"totalTime\": " << summary.totalTime << ",\n";
    ss << "      \"utilization\": " << summary.utilization << ",\n";
    ss << "      \"missedDeadlineRate\": " << summary.missedDeadlineRate << ",\n";
    ss << "      \"createdAt\": \"" << summary.createdAt << "\"\n";
    ss << "    }";
    
    return ss.str();
}

std::string DashboardController::statisticsToJson(const DashboardStatistics& stats) const {
    std::stringstream ss;
    ss << std::fixed << std::setprecision(4);
    ss << "{\n";
    ss << "  \"totalExperiments\": " << stats.totalExperiments << ",\n";
    ss << "  \"totalTasks\": " << stats.totalTasks << ",\n";
    ss << "  \"totalSchedulers\": " << stats.totalSchedulers << ",\n";
    ss << "  \"avgUtilization\": " << stats.avgUtilization << ",\n";
    ss << "  \"avgMissedDeadlineRate\": " << stats.avgMissedDeadlineRate << ",\n";
    ss << "  \"lastExperimentTime\": \"" << stats.lastExperimentTime << "\"\n";
    ss << "}\n";
    
    return ss.str();
}

std::string DashboardController::comparisonToJson(const std::vector<SchedulerComparison>& comparisons) const {
    std::stringstream ss;
    ss << std::fixed << std::setprecision(4);
    ss << "{\n";
    ss << "  \"comparisons\": [\n";
    
    for (size_t i = 0; i < comparisons.size(); ++i) {
        const auto& comp = comparisons[i];
        ss << "    {\n";
        ss << "      \"schedulerName\": \"" << comp.schedulerName << "\",\n";
        ss << "      \"totalTime\": " << comp.totalTime << ",\n";
        ss << "      \"utilization\": " << comp.utilization << ",\n";
        ss << "      \"missedDeadlines\": " << comp.missedDeadlines << ",\n";
        ss << "      \"avgResponseTime\": " << comp.avgResponseTime << "\n";
        ss << "    }";
        if (i < comparisons.size() - 1) ss << ",";
        ss << "\n";
    }
    
    ss << "  ],\n";
    ss << "  \"count\": " << comparisons.size() << "\n";
    ss << "}\n";
    
    return ss.str();
}

} // namespace ahs::dashboard
