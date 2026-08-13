#include "Core.h"

#include <algorithm>
#include <stdexcept>

namespace ahs {

Core::Core(int id) : id_(id) {
    if (id < 0) {
        throw std::invalid_argument("core id must be non-negative");
    }
}

int Core::id() const noexcept {
    return id_;
}

bool Core::isBusy() const noexcept {
    return running_.has_value();
}

std::optional<int> Core::runningTask() const noexcept {
    return running_;
}

std::optional<int> Core::cpuCompletionTime() const noexcept {
    return burstEnd_;
}

std::optional<int> Core::preemptionTime() const noexcept {
    return preempt_;
}

std::optional<int> Core::nextEventTime() const noexcept {
    if (!isBusy()) {
        return std::nullopt;
    }
    if (burstEnd_.has_value() && preempt_.has_value()) {
        return std::min(*burstEnd_, *preempt_);
    }
    if (burstEnd_.has_value()) {
        return burstEnd_;
    }
    return preempt_;
}

int Core::busyTime() const noexcept {
    return busyTime_;
}

int Core::idleTime() const noexcept {
    return idleTime_;
}

void Core::assign(int taskId, int cpuBurstEnd, std::optional<int> preempt) {
    if (isBusy()) {
        throw std::logic_error(
            "cannot assign a task to a core that already has a running task");
    }
    if (taskId < 0) {
        throw std::invalid_argument("task id must be non-negative");
    }
    if (cpuBurstEnd < 0) {
        throw std::invalid_argument("cpu burst end must be non-negative");
    }
    if (preempt.has_value() && *preempt < 0) {
        throw std::invalid_argument("preemption time must be non-negative");
    }
    running_ = taskId;
    burstEnd_ = cpuBurstEnd;
    preempt_ = preempt;
}

void Core::release() noexcept {
    running_ = std::nullopt;
    burstEnd_ = std::nullopt;
    preempt_ = std::nullopt;
}

void Core::recordBusy(int time) {
    if (time < 0) {
        throw std::invalid_argument("busy time must be non-negative");
    }
    busyTime_ += time;
}

void Core::recordIdle(int time) {
    if (time < 0) {
        throw std::invalid_argument("idle time must be non-negative");
    }
    idleTime_ += time;
}

} // namespace ahs