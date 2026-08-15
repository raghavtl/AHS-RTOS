#include "MultiCoreMetrics.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <numeric>
#include <sstream>
#include <string>

namespace ahs {

// ============================================================================
// PerCoreMetrics
// ============================================================================

double PerCoreMetrics::overallUtilization() const {
    if (busyTime + idleTime == 0) return 0.0;
    return static_cast<double>(busyTime) / static_cast<double>(busyTime + idleTime);
}

std::string PerCoreMetrics::summary() const {
    std::ostringstream s;
    s << "Core " << coreId << ": busy=" << busyTime << " idle=" << idleTime
      << " util=" << std::fixed << std::setprecision(2) << utilization
      << " tasks=" << taskCount << " q-ex=" << quantumExpirations
      << " ctx-sw=" << contextSwitches;
    return s.str();
}

// ============================================================================
// MultiCoreMetrics
// ============================================================================

MultiCoreMetrics::MultiCoreMetrics() = default;

MultiCoreMetrics::MultiCoreMetrics(std::vector<PerCoreMetrics> perCore,
                                   int totalBusyTime,
                                   int totalIdleTime,
                                   int totalTaskCount)
    : perCore_(std::move(perCore)),
      totalBusyTime_(totalBusyTime),
      totalIdleTime_(totalIdleTime),
      totalTaskCount_(totalTaskCount)
{
}

void MultiCoreMetrics::addCore(const PerCoreMetrics& metric) {
    perCore_.push_back(metric);
}

double MultiCoreMetrics::overallUtilization() const {
    if (perCore_.empty()) return 0.0;
    double sum = 0.0;
    for (const auto& m : perCore_) {
        sum += m.utilization;
    }
    return sum / static_cast<double>(perCore_.size());
}

int MultiCoreMetrics::averageUtilization() const {
    if (perCore_.empty()) return 0;
    int sum = 0;
    for (const auto& m : perCore_) {
        sum += (m.utilization > 0.0 ? static_cast<int>(m.utilization * 100.0) : 0);
    }
    return sum / static_cast<int>(perCore_.size());
}

double MultiCoreMetrics::loadImbalance() const {
    if (perCore_.size() <= 1) return 0.0;
    double avg = overallUtilization();
    if (avg <= 0.0) return 1.0;
    double sumSqDiff = 0.0;
    for (const auto& m : perCore_) {
        double diff = m.utilization - avg;
        sumSqDiff += diff * diff;
    }
    return std::sqrt(sumSqDiff / static_cast<double>(perCore_.size()));
}

bool MultiCoreMetrics::allCoresBalanced(double threshold) const {
    if (perCore_.size() <= 1) return true;
    return loadImbalance() <= threshold;
}

std::string MultiCoreMetrics::summary() const {
    std::ostringstream s;
    s << "MultiCoreMetrics: " << coreCount() << " cores\n";
    s << "  total busy time: " << totalBusyTime_ << "\n";
    s << "  total idle time: " << totalIdleTime_ << "\n";
    s << "  total task count: " << totalTaskCount_ << "\n";
    s << "  overall utilization: " << std::fixed << std::setprecision(2)
      << overallUtilization() << "\n";
    s << "  average utilization: " << averageUtilization() << "%\n";
    s << "  load imbalance: " << std::fixed << std::setprecision(3)
      << loadImbalance() << "\n";
    s << "  all cores balanced: " << (allCoresBalanced() ? "YES" : "NO") << "\n";
    for (const auto& m : perCore_) {
        s << "  " << m.summary() << "\n";
    }
    return s.str();
}

std::string MultiCoreMetrics::perCoreSummary() const {
    std::ostringstream s;
    for (const auto& m : perCore_) {
        s << m.summary() << "\n";
    }
    return s.str();
}

// ============================================================================
// Free functions for metrics output
// ============================================================================

void printMultiCoreMetricsSummary(const MultiCoreMetrics& metrics) {
    std::cout << metrics.summary();
}

void printPerCoreMetricsDetail(const MultiCoreMetrics& metrics) {
    std::cout << metrics.perCoreSummary();
}

} // namespace ahs