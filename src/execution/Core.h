#pragma once

#include <optional>

namespace ahs {

/*
 * Core
 *
 * Phase 9. Represents ONE simulated CPU core.
 *
 * Responsibilities:
 *  - carry a deterministic core ID (0, 1, 2, ...)
 *  - track whether the core is busy and which task currently runs on it
 *  - track when the assigned task's current CPU burst finishes
 *  - track when the assigned task's time quantum expires (preemption),
 *    if the active scheduler uses a quantum
 *  - account busy time and idle time
 *
 * The Core is a pure resource model: it records what the ExecutionEngine
 * assigns to it and reports state on demand. It never chooses a task and
 * never runs task logic.
 *
 * Invariants:
 *  - at most one task is assigned to a core at any moment
 *  - a busy core always has a CPU burst end time
 *  - release() from an idle core is a safe no-op
 */
class Core {
public:
    explicit Core(int id);

    [[nodiscard]] int id() const noexcept;
    // True when a task is currently assigned (RUNNING) to this core.
    [[nodiscard]] bool isBusy() const noexcept;
    // Task running on this core; nullopt when idle.
    [[nodiscard]] std::optional<int> runningTask() const noexcept;
    // Time at which the assigned task's current CPU burst completes.
    [[nodiscard]] std::optional<int> cpuCompletionTime() const noexcept;
    // Time at which the assigned task is preempted by its quantum, if any.
    [[nodiscard]] std::optional<int> preemptionTime() const noexcept;
    // Earliest future event for this core (burst completion or preemption).
    [[nodiscard]] std::optional<int> nextEventTime() const noexcept;

    // Accumulated simulated-time accounting for this core.
    [[nodiscard]] int busyTime() const noexcept;
    [[nodiscard]] int idleTime() const noexcept;

    /*
     * Assign a task to an idle core for a CPU burst ending at cpuBurstEnd.
     * preempt, when set, schedules a quantum preemption at that time.
     * Throws std::logic_error if the core is already busy and
     * std::invalid_argument for negative task IDs or burst ends.
     */
    void assign(int taskId, int cpuBurstEnd, std::optional<int> preempt);

    // Clear the assignment. Safe no-op when the core is already idle.
    void release() noexcept;

    // Record simulated busy time the core spent executing (called by the
    // engine when the assigned task executes).
    void recordBusy(int time);
    // Record simulated idle time the core spent with no assigned task.
    void recordIdle(int time);

private:
    int id_;
    std::optional<int> running_;
    std::optional<int> burstEnd_;
    std::optional<int> preempt_;
    int busyTime_ = 0;
    int idleTime_ = 0;
};

} // namespace ahs