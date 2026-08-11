#pragma once

#include <vector>
#include "../core/Task.h"

namespace ahs {

class Workload {
public:
    Workload() = default;

    void addTask(Task task);
    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] std::size_t taskCount() const noexcept;
    [[nodiscard]] const Task& operator[](std::size_t index) const;
    [[nodiscard]] const std::vector<Task>& tasks() const noexcept;

    [[nodiscard]] std::vector<Task>::const_iterator begin() const noexcept;
    [[nodiscard]] std::vector<Task>::const_iterator end() const noexcept;

private:
    std::vector<Task> tasks_;
};

} // namespace ahs
