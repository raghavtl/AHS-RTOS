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
    // Simulated core that produced a core-bound event (CPU_STARTED,
    // CPU_COMPLETED, PREEMPTED, CPU_IDLE). Nullopt for task-level events
    // such as arrivals, I/O transitions, and task completion.
    std::optional<int> coreId;
};

// Per-core execution accounting of a multi-core (or single-core) run.
// utilization is busyTime / totalTime and is 0 when totalTime is 0.
struct CoreExecutionMetrics {
    int coreId = 0;
    int busyTime = 0;
    int idleTime = 0;
    double utilization = 0.0;
};

class ExecutionResult {
public:
    ExecutionResult() = default;

    [[nodiscard]] const std::vector<TraceEvent>& trace() const noexcept;
    [[nodiscard]] std::size_t taskCount() const noexcept;
    [[nodiscard]] int totalTime() const noexcept;
    [[nodiscard]] int cpuBusyTime() const noexcept;
    [[nodiscard]] int cpuIdleTime() const noexcept;
    // Number of simulated CPU cores used to produce this result.
    [[nodiscard]] std::size_t coreCount() const noexcept;
    // Per-core busy/idle time and utilization (busy / totalTime).
    [[nodiscard]] std::vector<CoreExecutionMetrics> perCoreMetrics() const;
    // Capacity-aware overall utilization:
    // totalBusy / (totalTime * coreCount). Never exceeds 1.0; 0 if totalTime
    // is 0. cpuBusyTime() / cpuIdleTime() are the sums over all cores.
    [[nodiscard]] double overallCapacityUtilization() const noexcept;
    [[nodiscard]] std::optional<int> completionTime(int taskId) const noexcept;
    [[nodiscard]] bool allCompleted() const noexcept;

private:
    friend class ExecutionEngine;

    void setTaskCount(std::size_t count);
    void setCoreCount(std::size_t count);
    void addTraceEvent(TraceEvent event);
    void setTotalTime(int time);
    void addCpuBusyTime(int time);
    void addCpuIdleTime(int time);
    void addCoreBusyTime(int coreId, int time);
    void addCoreIdleTime(int coreId, int time);
    void setCompletionTime(int taskId, int time);

    std::vector<TraceEvent> trace_;
    std::size_t taskCount_ = 0;
    int totalTime_ = 0;
    int cpuBusyTime_ = 0;
    int cpuIdleTime_ = 0;
    std::size_t coreCount_ = 0;
    std::vector<int> perCoreBusy_;
    std::vector<int> perCoreIdle_;
    std::map<int, int> completionTimes_;
};

} // namespace ahs