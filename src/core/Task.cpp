#include "Task.h"
#include <algorithm>

namespace ahs {

Task::Task(int id, int arrivalTime, int priority, int deadline, int period, int wcet,
           TaskCriticality criticality)
    : id_(id), arrival_(arrivalTime), readyTime_(arrivalTime), priority_(priority), deadline_(deadline), period_(period), wcet_(wcet), criticality_(criticality),
      state_(TaskState::NEW), currentIndex_(0), executed_(false), immutableCompleted_(false) {
    if (id < 0) throw std::invalid_argument("id must be non-negative");
    if (arrivalTime < 0) throw std::invalid_argument("arrival must be non-negative");
}

int Task::getId() const { return id_; }
int Task::getArrivalTime() const { return arrival_; }
int Task::getPriority() const { return priority_; }
int Task::getDeadline() const { return deadline_; }
int Task::getPeriod() const { return period_; }
int Task::getWcet() const { return wcet_; }

TaskState Task::getState() const { return state_; }

void Task::addPhase(PhaseType type, int duration) {
    if (duration <= 0) throw std::invalid_argument("duration must be positive");
    if (immutableCompleted_) throw std::logic_error("task completed");
    if (state_ != TaskState::NEW) throw std::logic_error("cannot add phases after state change");
    if (executed_) throw std::logic_error("cannot add phases after execution started");
    phases_.push_back(Phase{type, duration, duration});
}

bool Task::hasMorePhases() const {
    return currentIndex_ < phases_.size();
}

const Phase& Task::getCurrentPhase() const {
    if (!hasMorePhases()) throw std::logic_error("no current phase");
    return phases_[currentIndex_];
}

int Task::getCurrentPhaseRemainingTime() const {
    if (!hasMorePhases()) return 0;
    return phases_[currentIndex_].remaining;
}

int Task::getTotalRemainingTime() const {
    int sum = 0;
    for (size_t i = currentIndex_; i < phases_.size(); ++i) sum += phases_[i].remaining;
    return sum;
}

const std::vector<Phase>& Task::getPhases() const {
    return phases_;
}

void Task::setState(TaskState s) {
    if (immutableCompleted_) throw std::logic_error("task is completed and immutable");
    // Disallow setting COMPLETED directly
    if (s == TaskState::COMPLETED) throw std::logic_error("cannot set COMPLETED directly");

    (void)0; // no-op; debug removed

    switch (state_) {
        case TaskState::NEW:
            if (s == TaskState::READY) { state_ = s; return; }
            throw std::logic_error("invalid transition from NEW");
        case TaskState::READY:
            if (s == TaskState::RUNNING) { state_ = s; return; }
            if (s == TaskState::READY) return;
            throw std::logic_error("invalid transition from READY");
        case TaskState::RUNNING:
            if (s == TaskState::READY) { state_ = s; return; }
            if (s == TaskState::WAITING_IO) { state_ = s; return; }
            if (s == TaskState::RUNNING) return;
            throw std::logic_error("invalid transition from RUNNING");
        case TaskState::WAITING_IO:
            if (s == TaskState::READY) { state_ = s; return; }
            if (s == TaskState::WAITING_IO) return;
            throw std::logic_error("invalid transition from WAITING_IO");
        default:
            throw std::logic_error("invalid state");
    }
}

void Task::setPriority(int p) {
    if (immutableCompleted_) throw std::logic_error("task is completed");
    if (p < 0) throw std::invalid_argument("priority must be non-negative");
    priority_ = p;
}

void Task::execute(int time) {
    if (immutableCompleted_) throw std::logic_error("task is completed");
    if (time < 0) throw std::invalid_argument("time must be non-negative");
    if (state_ != TaskState::RUNNING && state_ != TaskState::WAITING_IO) {
        throw std::logic_error(std::string("task must be RUNNING to execute; current state=") + std::to_string(static_cast<int>(state_)));
    }
    if (!hasMorePhases()) throw std::logic_error("no phases to execute");
    executed_ = true;
    Phase &ph = phases_[currentIndex_];
    int toConsume = std::min(time, ph.remaining);
    ph.remaining -= toConsume;
}

void Task::advancePhase() {
    if (immutableCompleted_) throw std::logic_error("task is completed");
    if (!hasMorePhases()) throw std::logic_error("no phases to advance");
    if (phases_[currentIndex_].remaining > 0) throw std::logic_error("current phase not finished");
    // advance
    ++currentIndex_;
    if (!hasMorePhases()) {
        state_ = TaskState::COMPLETED;
        immutableCompleted_ = true;
    }
}

} // namespace ahs
