#include "ExecutionResult.h"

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

void ExecutionResult::setTaskCount(std::size_t count) {
    taskCount_ = count;
}

void ExecutionResult::addTraceEvent(TraceEvent event) {
    trace_.push_back(event);
}

void ExecutionResult::setTotalTime(int time) {
    totalTime_ = time;
}

void ExecutionResult::addCpuBusyTime(int time) {
    cpuBusyTime_ += time;
}

void ExecutionResult::addCpuIdleTime(int time) {
    cpuIdleTime_ += time;
}

void ExecutionResult::setCompletionTime(int taskId, int time) {
    completionTimes_[taskId] = time;
}

} // namespace ahs