#include "DashboardDataProvider.h"
#include <algorithm>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <cmath>

namespace ahs::dashboard {

DashboardDataProvider::DashboardDataProvider() = default;

DashboardDataProvider::~DashboardDataProvider() = default;

std::vector<ExperimentSummary> DashboardDataProvider::getRecentExperiments(int limit) const {
    auto experiments = loadExperiments();
    
    if (experiments.size() > static_cast<size_t>(limit)) {
        experiments.erase(experiments.begin() + limit, experiments.end());
    }
    
    return experiments;
}

std::optional<std::string> DashboardDataProvider::getExperimentDetail(const std::string& id) const {
    auto experiments = loadExperiments();
    
    for (const auto& exp : experiments) {
        if (exp.id == id) {
            std::stringstream ss;
            ss << "{\n"
               << "  \"id\": \"" << exp.id << "\",\n"
               << "  \"schedulerName\": \"" << exp.schedulerName << "\",\n"
               << "  \"taskCount\": " << exp.taskCount << ",\n"
               << "  \"totalTime\": " << exp.totalTime << ",\n"
               << "  \"utilization\": " << std::fixed << std::setprecision(4) << exp.utilization << ",\n"
               << "  \"missedDeadlineRate\": " << exp.missedDeadlineRate << ",\n"
               << "  \"createdAt\": \"" << exp.createdAt << "\"\n"
               << "}\n";
            return ss.str();
        }
    }
    
    return std::nullopt;
}

std::vector<SchedulerComparison> DashboardDataProvider::getComparison(const std::vector<std::string>& ids) const {
    std::vector<SchedulerComparison> comparisons;
    auto experiments = loadExperiments();
    
    for (const auto& id : ids) {
        for (const auto& exp : experiments) {
            if (exp.id == id) {
                comparisons.push_back({
                    exp.schedulerName,
                    exp.totalTime,
                    exp.utilization,
                    static_cast<int>(exp.missedDeadlineRate * exp.taskCount),
                    exp.totalTime / static_cast<double>(std::max(1, exp.taskCount))
                });
                break;
            }
        }
    }
    
    return comparisons;
}

DashboardStatistics DashboardDataProvider::getStatistics() const {
    auto experiments = loadExperiments();
    return calculateStatistics(experiments);
}

std::vector<SchedulerComparison> DashboardDataProvider::getSchedulerStats() const {
    auto experiments = loadExperiments();
    std::vector<SchedulerComparison> stats;
    
    std::vector<std::string> schedulers;
    for (const auto& exp : experiments) {
        if (std::find(schedulers.begin(), schedulers.end(), exp.schedulerName) == schedulers.end()) {
            schedulers.push_back(exp.schedulerName);
        }
    }
    
    for (const auto& scheduler : schedulers) {
        int totalTime = 0;
        double totalUtil = 0.0;
        int totalMissed = 0;
        int count = 0;
        
        for (const auto& exp : experiments) {
            if (exp.schedulerName == scheduler) {
                totalTime += exp.totalTime;
                totalUtil += exp.utilization;
                totalMissed += static_cast<int>(exp.missedDeadlineRate * exp.taskCount);
                count++;
            }
        }
        
        if (count > 0) {
            stats.push_back({
                scheduler,
                totalTime / count,
                totalUtil / count,
                totalMissed / count,
                totalTime / static_cast<double>(count)
            });
        }
    }
    
    return stats;
}

std::vector<ExperimentSummary> DashboardDataProvider::getExperimentsByScheduler(
    const std::string& scheduler, int limit) const {
    auto experiments = loadExperiments();
    std::vector<ExperimentSummary> filtered;
    
    for (const auto& exp : experiments) {
        if (exp.schedulerName == scheduler) {
            filtered.push_back(exp);
        }
    }
    
    if (filtered.size() > static_cast<size_t>(limit)) {
        filtered.erase(filtered.begin() + limit, filtered.end());
    }
    
    return filtered;
}

std::string DashboardDataProvider::getTimelineData(int days) const {
    (void)days;
    auto experiments = loadExperiments();
    
    std::stringstream ss;
    ss << "[\n";
    
    for (size_t i = 0; i < experiments.size(); ++i) {
        const auto& exp = experiments[i];
        ss << "  {\n"
           << "    \"date\": \"" << exp.createdAt << "\",\n"
           << "    \"scheduler\": \"" << exp.schedulerName << "\",\n"
           << "    \"utilization\": " << std::fixed << std::setprecision(4) << exp.utilization << ",\n"
           << "    \"totalTime\": " << exp.totalTime << "\n"
           << "  }";
        if (i < experiments.size() - 1) ss << ",";
        ss << "\n";
    }
    
    ss << "]\n";
    return ss.str();
}

std::vector<ExperimentSummary> DashboardDataProvider::loadExperiments() const {
    // Returns empty list - integration with ExperimentStore would go here
    return {};
}

DashboardStatistics DashboardDataProvider::calculateStatistics(
    const std::vector<ExperimentSummary>& experiments) const {
    
    DashboardStatistics stats{};
    
    if (experiments.empty()) {
        stats.totalExperiments = 0;
        stats.totalTasks = 0;
        stats.totalSchedulers = 0;
        stats.avgUtilization = 0.0;
        stats.avgMissedDeadlineRate = 0.0;
        stats.lastExperimentTime = "N/A";
        return stats;
    }
    
    stats.totalExperiments = experiments.size();
    std::vector<std::string> schedulers;
    
    double totalUtil = 0.0;
    double totalMissed = 0.0;
    int totalTasks = 0;
    
    for (const auto& exp : experiments) {
        totalUtil += exp.utilization;
        totalMissed += exp.missedDeadlineRate;
        totalTasks += exp.taskCount;
        
        if (std::find(schedulers.begin(), schedulers.end(), exp.schedulerName) == schedulers.end()) {
            schedulers.push_back(exp.schedulerName);
        }
    }
    
    stats.avgUtilization = totalUtil / experiments.size();
    stats.avgMissedDeadlineRate = totalMissed / experiments.size();
    stats.totalTasks = totalTasks;
    stats.totalSchedulers = schedulers.size();
    stats.lastExperimentTime = experiments.back().createdAt;
    
    return stats;
}

} // namespace ahs::dashboard
