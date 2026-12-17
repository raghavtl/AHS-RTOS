#include "ExecutionResult.h"
#include <string_view>

#include <limits>

#include <stdexcept>

namespace ahs {

const std::vector<TraceEvent>& ExecutionResult::trace() const noexcept {
    return trace_;
}

std::size_t ExecutionResult::taskCount() const noexcept {
    return taskCount_;
}

int ExecutionResult::totalTime() const noexcept {
    return totalTime_;
}

int ExecutionResult::cpuBusyTime() const noexcept {
    return cpuBusyTime_;
}

int ExecutionResult::cpuIdleTime() const noexcept {
    return cpuIdleTime_;
}

std::size_t ExecutionResult::coreCount() const noexcept {
    return coreCount_;
}

std::vector<CoreExecutionMetrics> ExecutionResult::perCoreMetrics() const {
    std::vector<CoreExecutionMetrics> metrics;
    metrics.reserve(perCoreBusy_.size());
    for (std::size_t i = 0; i < perCoreBusy_.size(); ++i) {
        CoreExecutionMetrics metric;
        metric.coreId = static_cast<int>(i);
        metric.busyTime = perCoreBusy_[i];
        metric.idleTime = perCoreIdle_[i];
        metric.utilization =
            totalTime_ > 0
                ? static_cast<double>(perCoreBusy_[i]) /
                      static_cast<double>(totalTime_)
                : 0.0;
        metrics.push_back(metric);
    }
    return metrics;
}

double ExecutionResult::overallCapacityUtilization() const noexcept {
    if (totalTime_ <= 0 || coreCount_ == 0) {
        return 0.0;
    }
    return static_cast<double>(cpuBusyTime_) /
           (static_cast<double>(totalTime_) *
            static_cast<double>(coreCount_));
}

std::optional<int> ExecutionResult::completionTime(int taskId) const noexcept {
    const auto it = completionTimes_.find(taskId);
    if (it == completionTimes_.end()) {
        return std::nullopt;
    }
    return it->second;
}

bool ExecutionResult::allCompleted() const noexcept {
    return completionTimes_.size() == taskCount_;
}

std::optional<TaskLatency> ExecutionResult::taskLatency(const Task& task) const {
    const auto completion = completionTime(task.getId());
    if (!completion) return std::nullopt;

    TaskLatency metrics{*completion, *completion - task.getArrivalTime(), 0, {}, {}};
    long long service = 0;
    for (const Phase& phase : task.getPhases()) service += phase.duration;
    // I/O delays progress concurrently with other tasks and have no device queue.
    metrics.readyWaiting = static_cast<int>(metrics.turnaround - service);
    const auto start = firstCpuStarts_.find(task.getId());
    if (start != firstCpuStarts_.end()) {
        metrics.firstCpuStart = start->second;
        metrics.response = start->second - task.getArrivalTime();
    }
    return metrics;
}

void ExecutionResult::setTaskCount(std::size_t count) {
    taskCount_ = count;
}

void ExecutionResult::setCoreCount(std::size_t count) {
    coreCount_ = count;
    perCoreQuantum_.assign(count, 0);
    perCorePolicy_.resize(count);
    perCoreBusy_.assign(count, 0);
    perCoreIdle_.assign(count, 0);
    perCoreMigrations_.assign(count, 0);
    perCoreSteals_.assign(count, 0);
}

void ExecutionResult::addTraceEvent(TraceEvent event) {
    trace_.push_back(event);
}

void ExecutionResult::setTotalTime(int time) {
    totalTime_ = time;
}

void ExecutionResult::addCpuBusyTime(int time) {
    if (time > std::numeric_limits<int>::max() - cpuBusyTime_) {
        throw std::overflow_error("aggregate CPU busy time exceeds the supported integer range");
    }
    cpuBusyTime_ += time;
}

void ExecutionResult::addCpuIdleTime(int time) {
    if (time > std::numeric_limits<int>::max() - cpuIdleTime_) {
        throw std::overflow_error("aggregate CPU idle time exceeds the supported integer range");
    }
    cpuIdleTime_ += time;
}

void ExecutionResult::addCoreBusyTime(int coreId, int time) {
    if (coreId < 0 || coreId >= static_cast<int>(perCoreBusy_.size())) {
        throw std::logic_error("core id out of range");
    }
    perCoreBusy_[coreId] += time;
}

void ExecutionResult::addCoreIdleTime(int coreId, int time) {
    if (coreId < 0 || coreId >= static_cast<int>(perCoreIdle_.size())) {
        throw std::logic_error("core id out of range");
    }
    perCoreIdle_[coreId] += time;
}

void ExecutionResult::setCompletionTime(int taskId, int time) {
    completionTimes_[taskId] = time;
}

const std::vector<int>& ExecutionResult::migrationsPerCore() const noexcept {
    return perCoreMigrations_;
}

const std::vector<int>& ExecutionResult::stealsPerCore() const noexcept {
    return perCoreSteals_;
}

int ExecutionResult::totalMigrations() const noexcept {
    return totalMigrations_;
}

int ExecutionResult::totalSteals() const noexcept {
    return totalSteals_;
}

const std::vector<std::string>& ExecutionResult::balancingDecisions() const noexcept {
    return balancingDecisions_;
}

void ExecutionResult::addCoreMigration(std::size_t coreId) {
    if (coreId >= perCoreMigrations_.size()) {
        throw std::logic_error("core id out of range");
    }
    perCoreMigrations_[coreId]++;
    totalMigrations_++;
}

void ExecutionResult::addCoreSteal(std::size_t coreId) {
    if (coreId >= perCoreSteals_.size()) {
        throw std::logic_error("core id out of range");
    }
    perCoreSteals_[coreId]++;
    totalSteals_++;
}

void ExecutionResult::addBalancingDecision(std::string decision) {
    balancingDecisions_.push_back(std::move(decision));
}

const std::vector<std::string>& ExecutionResult::globalDecisions() const noexcept {
    return globalDecisions_;
}

int ExecutionResult::globalQueueMaxLength() const noexcept {
    return std::string_view(queueMode_) == "global" ? readyQueueMaxLength() : 0;
}

int ExecutionResult::globalQueueTotalEnqueues() const noexcept {
    return std::string_view(queueMode_) == "global" ? readyQueueTotalEnqueues() : 0;
}

void ExecutionResult::addGlobalDecision(std::string decision) {
    globalDecisions_.push_back(std::move(decision));
}

void ExecutionResult::setGlobalQueueStats(int maxLength, int totalEnqueues) {
    globalQueueMaxLength_ = maxLength;
    globalQueueTotalEnqueues_ = totalEnqueues;
}

} // namespace ahs
