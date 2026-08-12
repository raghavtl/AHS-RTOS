#include <iostream>
#include <memory>
#include <string>
#include "src/core/System.h"
#include "src/execution/ExecutionEngine.h"
#include "src/scheduler/Scheduler.h"
#include "src/scheduler/FCFSScheduler.h"
#include "src/scheduler/SJFScheduler.h"
#include "src/scheduler/PriorityScheduler.h"
#include "src/scheduler/RoundRobinScheduler.h"
#include "src/scheduler/EDFScheduler.h"
#include "src/scheduler/RMScheduler.h"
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
        case ahs::EventType::PREEMPTED: return "PREEMPTED";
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

static void printUsage(const char* prog) {
    std::cerr << "Usage: " << prog << " [scheduler]\n";
    std::cerr << "Available schedulers:\n";
    std::cerr << "  lowestid  - LowestTaskId (Phase 5 baseline)\n";
    std::cerr << "  fcfs      - First-Come, First-Served\n";
    std::cerr << "  sjf       - Shortest Job First\n";
    std::cerr << "  priority  - Priority (higher numeric = higher priority)\n";
    std::cerr << "  rr        - Round Robin (quantum=2)\n";
    std::cerr << "  rr4       - Round Robin (quantum=4)\n";
    std::cerr << "  edf       - Earliest Deadline First\n";
    std::cerr << "  rm        - Rate Monotonic\n";
    std::cerr << "  all       - Run all schedulers\n";
    std::cerr << "Default: lowestid\n";
}

static std::unique_ptr<ahs::Scheduler> createScheduler(const std::string& name) {
    if (name == "lowestid") return std::make_unique<ahs::LowestTaskIdScheduler>();
    if (name == "fcfs")     return std::make_unique<ahs::FCFSScheduler>();
    if (name == "sjf")      return std::make_unique<ahs::SJFScheduler>();
    if (name == "priority") return std::make_unique<ahs::PriorityScheduler>();
    if (name == "rr")       return std::make_unique<ahs::RoundRobinScheduler>(2);
    if (name == "rr4")      return std::make_unique<ahs::RoundRobinScheduler>(4);
    if (name == "edf")      return std::make_unique<ahs::EDFScheduler>();
    if (name == "rm")       return std::make_unique<ahs::RMScheduler>();
    return nullptr;
}

static void runWithScheduler(
    const ahs::Workload& workload,
    std::unique_ptr<ahs::Scheduler> scheduler) {

    std::cout << "==================================================\n";
    std::cout << "AHS-RTOS EXECUTION SIMULATION\n";
    std::cout << "==================================================\n";
    std::cout << "Scheduler: " << scheduler->name() << "\n";
    if (scheduler->getQuantum() > 0) {
        std::cout << "Quantum:   " << scheduler->getQuantum() << "\n";
    }
    std::cout << "\n";

    ahs::ExecutionEngine engine(workload, std::move(scheduler));
    const ahs::ExecutionResult result = engine.run();

    for (const auto& event : result.trace()) {
        if (event.type == ahs::EventType::CPU_IDLE) {
            std::cout << "Time " << event.startTime << "-" << event.endTime
                      << ": CPU " << eventName(event.type) << "\n";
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
    std::cout << "\n";
}

int main(int argc, char* argv[]) {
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
            std::cout << (phase.type == ahs::PhaseType::CPU ? "CPU" : "IO")
                      << "(" << phase.duration << ")";
            if (i + 1 < phases.size()) {
                std::cout << " -> ";
            }
        }
        std::cout << "\n\n";
    }

    std::string schedulerName = "lowestid";
    if (argc >= 2) {
        schedulerName = argv[1];
    }

    if (schedulerName == "all") {
        const char* schedulers[] = {
            "lowestid", "fcfs", "sjf", "priority", "rr", "rr4", "edf", "rm"
        };
        for (const char* name : schedulers) {
            runWithScheduler(workload, createScheduler(name));
        }
    } else if (schedulerName == "help" || schedulerName == "-h" || schedulerName == "--help") {
        printUsage(argv[0]);
        return 0;
    } else {
        auto scheduler = createScheduler(schedulerName);
        if (!scheduler) {
            std::cerr << "Unknown scheduler: " << schedulerName << "\n\n";
            printUsage(argv[0]);
            return 1;
        }
        runWithScheduler(workload, std::move(scheduler));
    }

    ahs::System sys;
    sys.start();
    return 0;
}
