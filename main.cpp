#include <iostream>
#include <memory>
#include "src/core/System.h"
#include "src/execution/ExecutionEngine.h"
#include "src/scheduler/Scheduler.h"
#include "src/workload/WorkloadParser.h"

static const char* eventName(ahs::EventType type) {
    switch (type) {
        case ahs::EventType::TASK_ARRIVED: return "ARRIVED";
        case ahs::EventType::CPU_STARTED: return "CPU";
        case ahs::EventType::CPU_COMPLETED: return "CPU_COMPLETED";
        case ahs::EventType::IO_STARTED: return "IO";
        case ahs::EventType::IO_COMPLETED: return "IO_COMPLETED";
        case ahs::EventType::TASK_COMPLETED: return "COMPLETED";
        case ahs::EventType::CPU_IDLE: return "CPU_IDLE";
    }
    return "UNKNOWN";
}

static const char* stateName(std::optional<ahs::TaskState> state) {
    if (!state.has_value()) {
        return "";
    }
    switch (*state) {
        case ahs::TaskState::NEW: return "NEW";
        case ahs::TaskState::READY: return "READY";
        case ahs::TaskState::RUNNING: return "RUNNING";
        case ahs::TaskState::WAITING_IO: return "WAITING_IO";
        case ahs::TaskState::COMPLETED: return "COMPLETED";
    }
    return "";
}

int main() {
    ahs::WorkloadParser parser("examples/workloads/basic_workload.txt");
    const auto workload = parser.parse();
    if (!parser.succeeded()) {
        const auto error = parser.error();
        std::cerr << "Workload parse error";
        if (error.line != 0) {
            std::cerr << " at line " << error.line;
        }
        if (error.taskId != 0) {
            std::cerr << " for task " << error.taskId;
        }
        std::cerr << ": " << error.message << std::endl;
        return 1;
    }

    std::cout << "==================================================\n";
    std::cout << "AHS-RTOS WORKLOAD\n";
    std::cout << "==================================================\n";
    std::cout << "Tasks: " << workload.taskCount() << "\n\n";

    for (const auto& task : workload) {
        std::cout << "Task " << task.getId() << "\n";
        std::cout << "Arrival: " << task.getArrivalTime() << "\n";
        std::cout << "Priority: " << task.getPriority() << "\n";
        std::cout << "Deadline: " << task.getDeadline() << "\n";
        std::cout << "Period: " << task.getPeriod() << "\n";
        std::cout << "WCET: " << task.getWcet() << "\n";
        std::cout << "Phases: ";
        const auto& phases = task.getPhases();
        for (std::size_t i = 0; i < phases.size(); ++i) {
            const auto& phase = phases[i];
            std::cout << (phase.type == ahs::PhaseType::CPU ? "CPU" : "IO") << "(" << phase.duration << ")";
            if (i + 1 < phases.size()) {
                std::cout << " -> ";
            }
        }
        std::cout << "\n\n";
    }

    std::cout << "==================================================\n";
    std::cout << "AHS-RTOS EXECUTION SIMULATION\n";
    std::cout << "==================================================\n";

    std::unique_ptr<ahs::Scheduler> scheduler =
        std::make_unique<ahs::LowestTaskIdScheduler>();
    std::cout << "Scheduler: " << scheduler->name()
              << " (Phase 5 baseline)\n\n";

    ahs::ExecutionEngine engine(workload, std::move(scheduler));
    const ahs::ExecutionResult result = engine.run();

    for (const auto& event : result.trace()) {
        if (event.type == ahs::EventType::CPU_IDLE) {
            std::cout << "Time " << event.startTime << "-" << event.endTime << ": CPU " << eventName(event.type) << "\n";
            continue;
        }
        std::cout << "Time " << event.startTime << ": T";
        if (event.taskId.has_value()) {
            std::cout << *event.taskId;
        } else {
            std::cout << "-";
        }
        std::cout << " " << eventName(event.type);
        const char* state = stateName(event.state);
        if (state[0] != '\0') {
            std::cout << " [" << state << "]";
        }
        std::cout << "\n";
    }

    std::cout << "\n==================================================\n";
    std::cout << "AHS-RTOS EXECUTION SUMMARY\n";
    std::cout << "==================================================\n";
    std::cout << "Total simulated time: " << result.totalTime() << "\n";
    std::cout << "CPU busy time:        " << result.cpuBusyTime() << "\n";
    std::cout << "CPU idle time:        " << result.cpuIdleTime() << "\n";
    for (std::size_t i = 0; i < workload.taskCount(); ++i) {
        const auto& task = workload[i];
        const auto completion = result.completionTime(task.getId());
        std::cout << "T" << task.getId() << " COMPLETED";
        if (completion.has_value()) {
            std::cout << " at time " << *completion;
        } else {
            std::cout << " (not completed)";
        }
        std::cout << "\n";
    }

    ahs::System sys;
    sys.start();
    return 0;
}