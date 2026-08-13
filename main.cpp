#include <iostream>
#include <memory>
#include <string>
#include "src/adaptive/AdaptiveScheduler.h"
#include "src/classification/WorkloadClassifier.h"
#include "src/core/System.h"
#include "src/execution/ExecutionEngine.h"
#include "src/scheduler/Scheduler.h"
#include "src/scheduler/FCFSScheduler.h"
#include "src/scheduler/SJFScheduler.h"
#include "src/scheduler/PriorityScheduler.h"
#include "src/scheduler/RoundRobinScheduler.h"
#include "src/scheduler/EDFScheduler.h"
#include "src/scheduler/RMScheduler.h"
#include "src/realtime/DeadlineAnalyzer.h"
#include "src/realtime/EDFAnalyzer.h"
#include "src/realtime/RMAnalyzer.h"
#include "src/realtime/SchedulabilityAnalyzer.h"
#include "src/realtime/UtilizationAnalyzer.h"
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

static void printUsage(const char* prog, std::ostream& out) {
    out << "Usage: " << prog << " [scheduler]\n";
    out << "Available schedulers:\n";
    out << "  lowestid  - LowestTaskId (Phase 5 baseline)\n";
    out << "  fcfs      - First-Come, First-Served\n";
    out << "  sjf       - Shortest Job First\n";
    out << "  priority  - Priority (higher numeric = higher priority)\n";
    out << "  rr        - Round Robin (quantum=2)\n";
    out << "  rr4       - Round Robin (quantum=4)\n";
    out << "  edf       - Earliest Deadline First\n";
    out << "  rm        - Rate Monotonic\n";
    out << "  all       - Run all schedulers\n";
    out << "  adaptive  - Classify workload and select a scheduler automatically\n";
    out << "Default: lowestid\n";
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

static const char* schedulabilityLabel(const ahs::AnalysisResult& result) {
    switch (result.status) {
        case ahs::SchedulabilityStatus::SCHEDULABLE: return "PASS";
        case ahs::SchedulabilityStatus::NOT_SCHEDULABLE: return "FAIL";
        case ahs::SchedulabilityStatus::NOT_PROVEN: return "INCONCLUSIVE";
        case ahs::SchedulabilityStatus::INVALID_INPUT: return "INVALID";
    }
    return "UNKNOWN";
}

static void runRealtimeAnalysis(
    const ahs::Workload& workload,
    const ahs::ExecutionResult& result,
    const std::string& schedulerName) {

    std::cout << "\n==================================================\n";
    std::cout << "REAL-TIME ANALYSIS\n";
    std::cout << "==================================================\n";
    std::cout << "Scheduler: " << schedulerName << "\n\n";

    const ahs::UtilizationAnalyzer utilizationAnalyzer;
    const ahs::UtilizationResult utilization =
        utilizationAnalyzer.analyze(workload);

    std::cout << "CPU Utilization: ";
    if (utilization.valid) {
        std::cout << utilization.totalUtilization << " ("
                  << utilization.taskCount << " task(s), capacity "
                  << utilization.capacity << ")\n";
        std::cout << "Capacity exceeded: "
                  << (utilization.exceedsCapacity ? "YES" : "NO") << "\n";
    } else {
        std::cout << "N/A (" << utilization.reason << ")\n";
    }

    const ahs::SchedulabilityAnalyzer schedulability;
    const ahs::AnalysisResult edfResult =
        schedulability.analyze(workload, ahs::RealtimePolicy::EDF);
    const ahs::AnalysisResult rmResult =
        schedulability.analyze(workload, ahs::RealtimePolicy::RATE_MONOTONIC);

    std::cout << "Schedulability (" << ahs::realtimePolicyName(ahs::RealtimePolicy::EDF)
              << "): " << schedulabilityLabel(edfResult) << "\n";
    std::cout << "  " << edfResult.reason << "\n";
    std::cout << "Schedulability (" << ahs::realtimePolicyName(ahs::RealtimePolicy::RATE_MONOTONIC)
              << "):  " << schedulabilityLabel(rmResult) << "\n";
    std::cout << "  " << rmResult.reason << "\n";

    const ahs::DeadlineAnalyzer deadlineAnalyzer;
    const ahs::OverallDeadlineResult deadlines =
        deadlineAnalyzer.analyze(workload, result);

    std::cout << "\nDeadline Analysis:\n";
    for (const auto& taskResult : deadlines.taskResults) {
        std::cout << "T" << taskResult.taskId << ":\n";
        std::cout << "Completion: ";
        if (taskResult.completionTime.has_value()) {
            std::cout << *taskResult.completionTime;
        } else {
            std::cout << "not completed";
        }
        std::cout << "\n";
        std::cout << "Deadline: " << taskResult.deadline << "\n";
        std::cout << "Status: "
                  << (taskResult.metDeadline ? "MET" : "MISSED") << "\n";
    }

    std::cout << "\nOverall:\n";
    std::cout << "All deadlines met: "
              << (deadlines.allDeadlinesMet ? "YES" : "NO") << "\n";
    std::cout << "Missed deadlines:  " << deadlines.missedCount << "\n";
}

static void runWithScheduler(
    const ahs::Workload& workload,
    std::unique_ptr<ahs::Scheduler> scheduler) {

    const std::string schedulerName = scheduler->name();

    std::cout << "==================================================\n";
    std::cout << "AHS-RTOS EXECUTION SIMULATION\n";
    std::cout << "==================================================\n";
    std::cout << "Scheduler: " << schedulerName << "\n";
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

    runRealtimeAnalysis(workload, result, schedulerName);
}

static void runAdaptive(const ahs::Workload& workload) {
    std::cout << "\n==================================================\n";
    std::cout << "AHS-RTOS WORKLOAD ANALYSIS\n";
    std::cout << "==================================================\n";

    const ahs::WorkloadClassifier classifier;
    const ahs::WorkloadClassification classification =
        classifier.classify(workload);

    if (!classification.valid) {
        std::cout << "Classification failed: " << classification.reason << "\n";
        return;
    }

    std::cout << "Tasks: " << classification.taskCount << "\n";
    std::cout << "Workload Type: "
              << ahs::workloadTypeName(classification.type) << "\n";
    std::cout << "Compute Mix: "
              << ahs::computeMixName(classification.computeMix) << "\n";
    if (classification.cpuIoRatio.has_value()) {
        std::cout << "CPU/I/O Ratio: " << *classification.cpuIoRatio << "\n";
    } else {
        std::cout << "CPU/I/O Ratio: N/A (no I/O work)\n";
    }
    std::cout << "CPU Execution: " << classification.totalCpuExecution << "\n";
    std::cout << "I/O Execution: " << classification.totalIoExecution << "\n";
    std::cout << "Real-Time: " << (classification.realTimePresent ? "YES" : "NO")
              << "\n";
    std::cout << "Periodic: " << (classification.periodicPresent ? "YES" : "NO")
              << "\n";
    std::cout << "Deadline-Sensitive: "
              << (classification.realTimePresent ? "YES" : "NO") << "\n";
    if (classification.hasUtilization) {
        std::cout << "Utilization: " << classification.totalUtilization << "\n";
    } else {
        std::cout << "Utilization: N/A (non-periodic workload)\n";
    }

    const ahs::SchedulabilityAnalyzer schedulability;
    const ahs::AnalysisResult edfResult =
        schedulability.analyze(workload, ahs::RealtimePolicy::EDF);
    const ahs::AnalysisResult rmResult =
        schedulability.analyze(workload, ahs::RealtimePolicy::RATE_MONOTONIC);

    const ahs::AdaptiveScheduler adaptive;
    const ahs::SchedulingRecommendation recommendation =
        adaptive.recommend(classification, edfResult, rmResult);

    std::cout << "\n==================================================\n";
    std::cout << "ADAPTIVE SCHEDULING DECISION\n";
    std::cout << "==================================================\n";
    std::cout << "Recommended Scheduler: " << recommendation.schedulerName()
              << "\n";
    std::cout << "Reason: " << recommendation.reason << "\n";
    // Full schedulability reasons are printed by the REAL-TIME ANALYSIS
    // section after execution; the decision section shows only the labels.
    std::cout << "Schedulability (EDF): " << schedulabilityLabel(edfResult)
              << "\n";
    std::cout << "Schedulability (RM):  " << schedulabilityLabel(rmResult)
              << "\n";

    if (recommendation.scheduler == ahs::RecommendedScheduler::NONE) {
        std::cout << "\nNo execution: no tasks to schedule.\n";
        return;
    }

    std::cout << "\n==================================================\n";
    std::cout << "EXECUTION\n";
    std::cout << "==================================================\n";
    runWithScheduler(workload, ahs::makeScheduler(recommendation.scheduler));
}

int main(int argc, char* argv[]) {
    // Handle help before any workload parsing, scheduler creation, or
    // execution: help must print usage and exit without touching the workload.
    if (argc >= 2) {
        const std::string arg = argv[1];
        if (arg == "--help" || arg == "-h" || arg == "help") {
            printUsage(argv[0], std::cout);
            return 0;
        }
    }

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
    } else if (schedulerName == "adaptive") {
        runAdaptive(workload);
    } else {
        auto scheduler = createScheduler(schedulerName);
        if (!scheduler) {
            std::cerr << "Unknown scheduler: " << schedulerName << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        runWithScheduler(workload, std::move(scheduler));
    }

    ahs::System sys;
    sys.start();
    return 0;
}
