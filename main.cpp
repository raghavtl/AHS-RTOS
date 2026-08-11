#include <iostream>
#include "src/core/System.h"
#include "src/workload/WorkloadParser.h"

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

    ahs::System sys;
    sys.start();
    return 0;
}
