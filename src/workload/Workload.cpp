#include "Workload.h"

namespace ahs {

void Workload::addTask(Task task) {
    tasks_.push_back(std::move(task));
}

bool Workload::empty() const noexcept {
    return tasks_.empty();
}

std::size_t Workload::taskCount() const noexcept {
    return tasks_.size();
}

const Task& Workload::operator[](std::size_t index) const {
    return tasks_.at(index);
}

const std::vector<Task>& Workload::tasks() const noexcept {
    return tasks_;
}

std::vector<Task>::const_iterator Workload::begin() const noexcept {
    return tasks_.begin();
}

std::vector<Task>::const_iterator Workload::end() const noexcept {
    return tasks_.end();
}

} // namespace ahs
