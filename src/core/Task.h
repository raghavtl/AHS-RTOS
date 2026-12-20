#pragma once

#include <vector>
#include <stdexcept>

namespace ahs {

enum class PhaseType { CPU, IO };

struct Phase {
    PhaseType type;
    int duration;
    int remaining;
};

enum class TaskState { NEW, READY, RUNNING, WAITING_IO, COMPLETED };

class Task {
public:
    Task(int id, int arrivalTime, int priority = 0, int deadline = 0, int period = 0, int wcet = 0);

    int getId() const;
    int getArrivalTime() const;
    int getReadyTime() const { return readyTime_; }
    void setReadyTime(int time) { readyTime_ = time; }
    int getPriority() const;
    int getDeadline() const;
    int getPeriod() const;
    int getWcet() const;

    TaskState getState() const;

    void addPhase(PhaseType type, int duration);
    bool hasMorePhases() const;
    const Phase& getCurrentPhase() const;
    int getCurrentPhaseRemainingTime() const;
    int getTotalRemainingTime() const;
    const std::vector<Phase>& getPhases() const;

    void setState(TaskState s);
    void setPriority(int p);

    void execute(int time);
    void advancePhase();

private:
    int id_;
    int arrival_;
    int readyTime_;
    int priority_;
    int deadline_;
    int period_;
    int wcet_;

    TaskState state_;
    std::vector<Phase> phases_;
    size_t currentIndex_;
    bool executed_; // whether execute() was called
    bool immutableCompleted_; // once completed
};

} // namespace ahs
