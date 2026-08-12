#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <vector>
#include "../core/Task.h"

namespace ahs {

enum class EventType {
    TASK_ARRIVED,
    CPU_STARTED,
    CPU_COMPLETED,
    IO_STARTED,
    IO_COMPLETED,
    TASK_COMPLETED,
    CPU_IDLE,
    PREEMPTED
};

struct TraceEvent {
    std::optional<int> taskId;
    EventType type;
    int startTime;
    int endTime;
    std::optional<TaskState> state;
};

class ExecutionResult {
public:
    ExecutionResult() = default;

    [[nodiscard]] const std::vector<TraceEvent>& trace() const noexcept;
    [[nodiscard]] std::size_t taskCount() const noexcept;
    [[nodiscard]] int totalTime() const noexcept;
    [[nodiscard]] int cpuBusyTime() const noexcept;
    [[nodiscard]] int cpuIdleTime() const noexcept;
    [[nodiscard]] std::optional<int> completionTime(int taskId) const noexcept;
    [[nodiscard]] bool allCompleted() const noexcept;

private:
    friend class ExecutionEngine;

    void setTaskCount(std::size_t count);
    void addTraceEvent(TraceEvent event);
    void setTotalTime(int time);
    void addCpuBusyTime(int time);
    void addCpuIdleTime(int time);
    void setCompletionTime(int taskId, int time);

    std::vector<TraceEvent> trace_;
    std::size_t taskCount_ = 0;
    int totalTime_ = 0;
    int cpuBusyTime_ = 0;
    int cpuIdleTime_ = 0;
    std::map<int, int> completionTimes_;
};

} // namespace ahs