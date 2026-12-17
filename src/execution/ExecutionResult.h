#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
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
    PREEMPTED,
    // Phase 15: a READY task moved between per-core queues. coreId is the
    // source core, targetCoreId the destination core.
    TASK_MIGRATED,
    TASK_STOLEN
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
    // Phase 15 migration/stealing destination core. Only set for
    // TASK_MIGRATED / TASK_STOLEN events, where coreId holds the source.
    std::optional<int> targetCoreId;
    std::optional<int> sliceBudget = std::nullopt;
    bool quantumExpired = false;
    std::string dispatchPolicy{};
};

// Per-core execution accounting of a multi-core (or single-core) run.
// utilization is busyTime / totalTime and is 0 when totalTime is 0.
struct CoreExecutionMetrics {
    int coreId = 0;
    int busyTime = 0;
    int idleTime = 0;
    double utilization = 0.0;
};

struct TaskLatency {
    int completion;
    int turnaround;
    int readyWaiting;
    std::optional<int> firstCpuStart;
    std::optional<int> response;
};

class ExecutionResult {
public:
    ExecutionResult() = default;
    [[nodiscard]] int coreQuantum(std::size_t core) const { return perCoreQuantum_.at(core); }
    [[nodiscard]] const std::string& corePolicy(std::size_t core) const { return perCorePolicy_.at(core); }
    [[nodiscard]] const char* queueMode() const noexcept { return queueMode_; }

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
    [[nodiscard]] std::optional<TaskLatency> taskLatency(const Task& task) const;
    [[nodiscard]] bool allCompleted() const noexcept;

    // Phase 15: real migration/stealing accounting. Every counter is
    // incremented by the ExecutionEngine exactly when a task is actually
    // moved between the per-core ready queues.
    // Per-core counts are totals of tasks RECEIVED by that core.
    [[nodiscard]] const std::vector<int>& migrationsPerCore() const noexcept;
    [[nodiscard]] const std::vector<int>& stealsPerCore() const noexcept;
    [[nodiscard]] int totalMigrations() const noexcept;
    [[nodiscard]] int totalSteals() const noexcept;
    // Human-readable log of every balancing/stealing decision actually
    // executed, in chronological order.
    [[nodiscard]] const std::vector<std::string>& balancingDecisions() const noexcept;

    // Phase 16: human-readable log of every global scheduling decision
    // (per-free-core G-EDF dispatch and any real cross-core migration),
    // in chronological order.
    [[nodiscard]] const std::vector<std::string>& globalDecisions() const noexcept;

    // Phase 16: global ready queue statistics. Max simultaneous length of
    // the single shared READY queue (0 when global scheduling was not
    // enabled) and the total number of successful enqueues (arrivals,
    // preemptions, I/O completions) that actually entered the queue.
    [[nodiscard]] int readyQueueMaxLength() const noexcept { return globalQueueMaxLength_; }
    [[nodiscard]] int readyQueueTotalEnqueues() const noexcept { return globalQueueTotalEnqueues_; }
    [[nodiscard]] int globalQueueMaxLength() const noexcept;
    [[nodiscard]] int globalQueueTotalEnqueues() const noexcept;

private:
    friend class ExecutionEngine;
    void setCoreQuantum(std::size_t core, int ticks) { perCoreQuantum_.at(core) = ticks; }
    void setCorePolicy(std::size_t core, std::string policy) { perCorePolicy_.at(core) = std::move(policy); }

    void setTaskCount(std::size_t count);
    void setCoreCount(std::size_t count);
    void addTraceEvent(TraceEvent event);
    void setTotalTime(int time);
    void addCpuBusyTime(int time);
    void addCpuIdleTime(int time);
    void addCoreBusyTime(int coreId, int time);
    void addCoreIdleTime(int coreId, int time);
    void setCompletionTime(int taskId, int time);
    void recordFirstCpuStart(int taskId, int time) { firstCpuStarts_.try_emplace(taskId, time); }
    void addCoreMigration(std::size_t coreId);
    void addCoreSteal(std::size_t coreId);
    void addBalancingDecision(std::string decision);
    void addGlobalDecision(std::string decision);
    void setGlobalQueueStats(int maxLength, int totalEnqueues);

    std::vector<TraceEvent> trace_;
    std::size_t taskCount_ = 0;
    int totalTime_ = 0;
    int cpuBusyTime_ = 0;
    int cpuIdleTime_ = 0;
    std::size_t coreCount_ = 0;
    const char* queueMode_ = "unknown";
    std::vector<int> perCoreQuantum_;
    std::vector<std::string> perCorePolicy_;
    std::vector<int> perCoreBusy_;
    std::vector<int> perCoreIdle_;
    std::map<int, int> completionTimes_;
    std::map<int, int> firstCpuStarts_;
    std::vector<int> perCoreMigrations_;
    std::vector<int> perCoreSteals_;
    int totalMigrations_ = 0;
    int totalSteals_ = 0;
    std::vector<std::string> balancingDecisions_;
    std::vector<std::string> globalDecisions_;
    int globalQueueMaxLength_ = 0;
    int globalQueueTotalEnqueues_ = 0;
};

} // namespace ahs
