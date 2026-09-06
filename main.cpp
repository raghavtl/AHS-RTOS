#include <set>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#ifdef _WIN32
#include <windows.h>
#endif
#include "src/adaptive/AdaptiveScheduler.h"
#include "src/classification/WorkloadClassifier.h"
#include "src/core/System.h"
#include "src/execution/ExecutionEngine.h"
#include "src/execution/ExecutionResult.h"
#include "src/scheduler/HybridScheduler.h"
#include "src/scheduler/MultiCoreMetrics.h"
#include "src/scheduler/Scheduler.h"
#include "src/scheduler/FCFSScheduler.h"
#include "src/scheduler/SJFScheduler.h"
#include "src/scheduler/PriorityScheduler.h"
#include "src/scheduler/RoundRobinScheduler.h"
#include "src/scheduler/EDFScheduler.h"
#include "src/scheduler/RMScheduler.h"
#include "src/scheduler/HybridScheduler.h"
#include "src/realtime/DeadlineAnalyzer.h"
#include "src/realtime/EDFAnalyzer.h"
#include "src/realtime/GlobalSchedulabilityAnalyzer.h"
#include "src/realtime/RMAnalyzer.h"
#include "src/realtime/SchedulabilityAnalyzer.h"
#include "src/realtime/UtilizationAnalyzer.h"
#include "src/workload/WorkloadParser.h"
#include "src/experiment/JsonResultWriter.h"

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
        case ahs::EventType::TASK_MIGRATED: return "MIGRATED";
        case ahs::EventType::TASK_STOLEN: return "STOLEN";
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
    out << "  edf       - Earliest Deadline First (absolute deadline = arrival + relative deadline)\n";
    out << "  rm        - Rate Monotonic (shorter period = higher fixed priority)\n";
    out << "  all       - Run all schedulers\n";
    out << "  adaptive  - Classify workload and select a scheduler automatically\n";
    out << "  hybrid    - Hybrid adaptive multi-core scheduling (Phase 12)\n";
    out << "  phase13   - Multi-core adaptive scheduling (Phase 13)\n";
    out << "  phase14   - Phase 14 per-core scheduling queue\n";
    out << "  phase15   - Phase 15 adaptive load balancing + work stealing\n";
    out << "              Usage: " << prog << " phase15 <cores> [workloadFile]\n";
    out << "              <cores> must be 1..64; workloadFile is optional\n";
    out << "              (default: examples/workloads/basic_workload.txt)\n";
    out << "  phase16   - Phase 16 global G-EDF multiprocessor scheduling\n";
    out << "              Usage: " << prog << " phase16 <cores> [workloadFile]\n";
    out << "              <cores> must be 1..64; workloadFile is optional\n";
    out << "              (default: examples/workloads/basic_workload.txt)\n";
    out << "  phase17   - Phase 17 global G-EDF schedulability analysis +\n";
    out << "              feasibility verification\n";
    out << "              Usage: " << prog << " phase17 <cores> [workloadFile]\n";
    out << "              <cores> must be 1..64; workloadFile is optional\n";
    out << "              (default: examples/workloads/basic_workload.txt)\n";
    out << "  multicore - Multi-core execution\n";
    out << "              Usage: " << prog << " multicore <cores> [scheduler]\n";
    out << "              <cores> must be 1..64; scheduler defaults to lowestid\n";
    out << "              and may be any scheduler above or 'adaptive'\n";
    out << "Default: lowestid\n";
    out << "\n";
    out << "Append --json to any mode to emit the deterministic machine-readable\n";
    out << "experiment document (Phase 18) on stdout instead of the human text.\n";
    out << "Example: " << prog << " phase17 2 examples/workloads/rt_workload.txt --json\n";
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

// Forward declarations
static void runWithScheduler(const ahs::Workload& workload, std::unique_ptr<ahs::Scheduler> scheduler);
static void runWithHybrid(const ahs::Workload& workload, std::size_t coreCount = 1);

// Hybrid scheduler creation
static std::unique_ptr<ahs::Scheduler> createHybridScheduler(const ahs::Workload& workload, std::size_t coreCount) {
    return std::make_unique<ahs::HybridScheduler>(workload, coreCount);
}

static void runWithHybrid(const ahs::Workload& workload, std::size_t coreCount) {
    std::cout << "==================================================\n";
    std::cout << "AHS-RTOS HYBRID ADAPTIVE SCHEDULING\n";
    std::cout << "==================================================\n";

    ahs::HybridScheduler scheduler(workload, coreCount);

    if (!scheduler.isValid()) {
        std::cout << "Hybrid decision failed: " << scheduler.getDecision().reason << "\n";
        return;
    }

    const auto& decision = scheduler.getDecision();
    const auto& profile = scheduler.getProfile();

    std::cout << "WORKLOAD ANALYSIS\n";
    std::cout << "-----------------\n";
    std::cout << "Tasks: " << profile.taskCount << "\n";
    std::cout << "Total CPU Execution: " << profile.totalCpuExecution << "\n";
    std::cout << "Total I/O Execution: " << profile.totalIoExecution << "\n";
    if (profile.cpuIoRatio.has_value()) {
        std::cout << "CPU/I/O Ratio: " << *profile.cpuIoRatio << "\n";
    }
    std::cout << "Real-Time Present: " << (profile.realTimePresent ? "YES" : "NO") << "\n";
    std::cout << "Periodic Present: " << (profile.periodicPresent ? "YES" : "NO") << "\n";
    std::cout << "All Periodic Real-Time: " << (profile.allPeriodicRealTime ? "YES" : "NO") << "\n";
    if (profile.hasUtilization) {
        std::cout << "Total Utilization: " << profile.totalUtilization << "\n";
    }
    std::cout << "Deadline Pressure (avg): " << profile.avgDeadlinePressure << "\n";
    std::cout << "Simultaneous Arrivals: " << (profile.simultaneousArrivals ? "YES" : "NO") << "\n";
    std::cout << "Core Count: " << profile.coreCount << "\n";
    std::cout << "\n";

    std::cout << "HYBRID DECISION\n";
    std::cout << "---------------\n";
    std::cout << "Selected Policy: " << ahs::hybridPolicyName(decision.selectedPolicy) << "\n";
    std::cout << "Real-Time Safe: " << (decision.realTimeSafe ? "YES" : "NO") << "\n";
    std::cout << "Reason: " << decision.reason << "\n";
    std::cout << "\n";

    std::cout << "DECISION FACTORS\n";
    std::cout << "----------------\n";
    for (const auto& factor : decision.factors) {
        std::cout << "  " << factor.name << " = " << factor.value << "  (" << factor.description << ")\n";
    }
    std::cout << "\n";

    std::cout << "SCHEDULABILITY ANALYSIS\n";
    std::cout << "-----------------------\n";

    ahs::SchedulabilityAnalyzer schedulability;
    const auto edfResult = schedulability.analyze(workload, ahs::RealtimePolicy::EDF);
    const auto rmResult = schedulability.analyze(workload, ahs::RealtimePolicy::RATE_MONOTONIC);

    std::cout << "EDF Analysis: " << schedulabilityLabel(edfResult) << " (" << edfResult.reason << ")\n";
    std::cout << "RM Analysis:  " << schedulabilityLabel(rmResult) << " (" << rmResult.reason << ")\n";
    std::cout << "\n";

    std::cout << "==================================================\n";
    std::cout << "EXECUTION\n";
    std::cout << "==================================================\n";

    runWithScheduler(workload, std::make_unique<ahs::HybridScheduler>(workload, coreCount));
}

// Phase 13: multi-core adaptive scheduling
static void runWithPhase13(const ahs::Workload& workload, std::size_t coreCount) {
    std::cout << "==================================================\n";
    std::cout << "AHS-RTOS PHASE 13 MULTI-CORE ADAPTIVE SCHEDULING\n";
    std::cout << "==================================================\n";

    ahs::HybridScheduler scheduler(workload, coreCount);

    if (!scheduler.isValid()) {
        std::cout << "Phase 13 decision failed: " << scheduler.getDecision().reason << "\n";
        return;
    }

    const auto& decision = scheduler.getDecision();
    const auto& profile = scheduler.getProfile();

    std::cout << "WORKLOAD ANALYSIS\n";
    std::cout << "-----------------\n";
    std::cout << "Tasks: " << profile.taskCount << "\n";
    std::cout << "Total CPU Execution: " << profile.totalCpuExecution << "\n";
    std::cout << "Total I/O Execution: " << profile.totalIoExecution << "\n";
    if (profile.cpuIoRatio.has_value()) {
        std::cout << "CPU/I/O Ratio: " << *profile.cpuIoRatio << "\n";
    }
    std::cout << "Real-Time Present: " << (profile.realTimePresent ? "YES" : "NO") << "\n";
    std::cout << "Periodic Present: " << (profile.periodicPresent ? "YES" : "NO") << "\n";
    std::cout << "All Periodic Real-Time: " << (profile.allPeriodicRealTime ? "YES" : "NO") << "\n";
    if (profile.hasUtilization) {
        std::cout << "Total Utilization: " << profile.totalUtilization << "\n";
    }
    std::cout << "Deadline Pressure (avg): " << profile.avgDeadlinePressure << "\n";
    std::cout << "Simultaneous Arrivals: " << (profile.simultaneousArrivals ? "YES" : "NO") << "\n";
    std::cout << "Core Count: " << profile.coreCount << "\n";
    std::cout << "\n";

    std::cout << "PHASE 13 DECISION\n";
    std::cout << "----------------\n";
    std::cout << "Selected Policy: " << ahs::hybridPolicyName(decision.selectedPolicy) << "\n";
    std::cout << "Real-Time Safe: " << (decision.realTimeSafe ? "YES" : "NO") << "\n";
    std::cout << "Reason: " << decision.reason << "\n";
    std::cout << "\n";

    std::cout << "PER-CORE POLICY ASSIGNMENT\n";
    std::cout << "-------------------------\n";
    std::cout << ahs::explainCorePolicyAssignment(profile, profile.coreCount);
    std::cout << "\n";

    std::cout << "DECISION FACTORS\n";
    std::cout << "----------------\n";
    for (const auto& factor : decision.factors) {
        std::cout << "  " << factor.name << " = " << factor.value << "  (" << factor.description << ")\n";
    }
    std::cout << "\n";

    std::cout << "SCHEDULABILITY ANALYSIS\n";
    std::cout << "-----------------------\n";

    ahs::SchedulabilityAnalyzer schedulability;
    const auto edfResult = schedulability.analyze(workload, ahs::RealtimePolicy::EDF);
    const auto rmResult = schedulability.analyze(workload, ahs::RealtimePolicy::RATE_MONOTONIC);

    std::cout << "EDF Analysis: " << schedulabilityLabel(edfResult) << " (" << edfResult.reason << ")\n";
    std::cout << "RM Analysis:  " << schedulabilityLabel(rmResult) << " (" << rmResult.reason << ")\n";
    std::cout << "\n";

    std::cout << "==================================================\n";
    std::cout << "EXECUTION\n";
    std::cout << "==================================================\n";

    // Use the MultiCoreScheduler via the HybridScheduler's selected scheduler
    // The selected scheduler is a MultiCoreScheduler for coreCount > 1
    auto execScheduler = scheduler.getDecision().selectedPolicy == ahs::HybridPolicy::NONE
        ? nullptr
        : std::make_unique<ahs::HybridScheduler>(workload, coreCount);

    if (execScheduler && execScheduler->isValid()) {
        ahs::ExecutionEngine engine(workload, std::move(execScheduler), coreCount);
        const ahs::ExecutionResult result = engine.run();

        for (const auto& event : result.trace()) {
            // Print trace events
            if (event.type == ahs::EventType::CPU_IDLE) {
                std::cout << "Time " << event.startTime << "-" << event.endTime
                          << ": ";
                if (event.coreId.has_value()) {
                    std::cout << "Core " << *event.coreId << " ";
                }
                std::cout << "CPU_IDLE\n";
                continue;
            }

            std::cout << "Time " << event.startTime << ": ";
            if (event.coreId.has_value()) {
                std::cout << "Core " << *event.coreId << " -> ";
            }
            std::cout << "T";
            if (event.taskId.has_value()) {
                std::cout << *event.taskId;
            } else {
                std::cout << "-";
            }
            std::cout << " " << (event.type == ahs::EventType::TASK_ARRIVED ? "ARRIVED"
                 : event.type == ahs::EventType::CPU_STARTED ? "CPU_STARTED"
                 : event.type == ahs::EventType::CPU_COMPLETED ? "CPU_COMPLETED"
                 : event.type == ahs::EventType::IO_STARTED ? "IO_STARTED"
                 : event.type == ahs::EventType::IO_COMPLETED ? "IO_COMPLETED"
                 : event.type == ahs::EventType::TASK_COMPLETED ? "TASK_COMPLETED"
                 : event.type == ahs::EventType::PREEMPTED ? "PREEMPTED"
                 : "UNKNOWN");
            const char* state = "";
            std::cout << "\n";
        }

        std::cout << "\n==================================================\n";
        std::cout << "PHASE 13 EXECUTION SUMMARY\n";
        std::cout << "==================================================\n";
        std::cout << "Total simulated time: " << result.totalTime() << "\n";
        std::cout << "CPU busy time:        " << result.cpuBusyTime() << "\n";
        std::cout << "CPU idle time:        " << result.cpuIdleTime() << "\n";

        // Per-core metrics from the result
        const auto& metrics = result.perCoreMetrics();
        std::cout << "Per-core utilization:\n";
        for (std::size_t i = 0; i < metrics.size(); ++i) {
            std::cout << "  Core " << i << ": busy=" << metrics[i].busyTime
                      << " idle=" << metrics[i].idleTime
                      << " util=" << metrics[i].utilization << "\n";
        }

        std::cout << "\nOverall capacity utilization "
                  << "(total busy / (time * cores)): "
                  << result.overallCapacityUtilization() << "\n\n";

        std::cout << "Task completion results:\n";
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

        std::cout << "\nDeadline results:\n";
        const ahs::DeadlineAnalyzer deadlineAnalyzer;
        const ahs::OverallDeadlineResult deadlines =
            deadlineAnalyzer.analyze(workload, result);

        for (std::size_t i = 0; i < deadlines.taskResults.size(); ++i) {
            const auto& taskResult = deadlines.taskResults[i];
            std::cout << "T" << taskResult.taskId << ": completion=";
            if (taskResult.completionTime.has_value()) {
                std::cout << *taskResult.completionTime;
            } else {
                std::cout << "not completed";
            }
            if (const ahs::Task* task = nullptr) { // findTask not needed here for display
            }
            std::cout << ", "
                      << (taskResult.metDeadline ? "MET" : "MISSED") << "\n";
        }
        std::cout << "All deadlines met: "
                  << (deadlines.allDeadlinesMet ? "YES" : "NO") << "\n";
        std::cout << "Missed deadlines:  " << deadlines.missedCount << "\n";

        // Phase 13 metrics summary
        std::cout << "\nPhase 13 Metrics Summary:\n";
        ahs::MultiCoreMetrics phase13Metrics;

        // Count tasks per core from trace events
        std::vector<int> tasksPerCore(result.coreCount(), 0);
        std::set<int> seenPerCore;
        for (std::size_t i = 0; i < result.trace().size(); ++i) {
            const auto& event = result.trace()[i];
            if (event.type == ahs::EventType::CPU_STARTED && event.coreId.has_value()) {
                std::size_t cid = static_cast<std::size_t>(*event.coreId);
                if (cid < tasksPerCore.size() && event.taskId.has_value()) {
                    // Use a set per core to count unique tasks
                    // Simple approach: increment on first CPU_STARTED per task per core
                    tasksPerCore[cid]++;
                }
            }
        }

        int totalTasksAssigned = 0;
        for (std::size_t i = 0; i < result.coreCount() && i < result.perCoreMetrics().size(); ++i) {
            ahs::PerCoreMetrics pc;
            pc.coreId = i;
            pc.busyTime = result.perCoreMetrics()[i].busyTime;
            pc.idleTime = result.perCoreMetrics()[i].idleTime;
            pc.utilization = result.perCoreMetrics()[i].utilization;
            pc.taskCount = tasksPerCore[i];
            totalTasksAssigned += tasksPerCore[i];
            phase13Metrics.addCore(pc);
        }
        phase13Metrics.setTotalBusyTime(result.cpuBusyTime());
        phase13Metrics.setTotalIdleTime(result.cpuIdleTime());
        phase13Metrics.setTotalTaskCount(static_cast<int>(workload.taskCount()));
        std::cout << phase13Metrics.summary();
    } else {
        std::cout << "No execution scheduler available.\n";
    }
}

// Phase 14: per-core scheduling queue
static void runWithPhase14(const ahs::Workload& workload, std::size_t coreCount) {
    std::cout << "==================================================\n";
    std::cout << "AHS-RTOS PHASE 14 PER-CORE SCHEDULING QUEUE\n";
    std::cout << "==================================================\n";

    ahs::HybridScheduler scheduler(workload, coreCount);

    if (!scheduler.isValid()) {
        std::cout << "Phase 14 decision failed: " << scheduler.getDecision().reason << "\n";
        return;
    }

    const auto& decision = scheduler.getDecision();
    const auto& profile = scheduler.getProfile();

    std::cout << "AHS-RTOS WORKLOAD\n";
    std::cout << "==================================================\n";
    std::cout << "Tasks: " << profile.taskCount << "\n";
    std::cout << "Total CPU Execution: " << profile.totalCpuExecution << "\n";
    std::cout << "Total I/O Execution: " << profile.totalIoExecution << "\n";
    if (profile.cpuIoRatio.has_value()) {
        std::cout << "CPU/I/O Ratio: " << *profile.cpuIoRatio << "\n";
    }
    std::cout << "Real-Time Present: " << (profile.realTimePresent ? "YES" : "NO") << "\n";
    std::cout << "Periodic Present: " << (profile.periodicPresent ? "YES" : "NO") << "\n";
    std::cout << "All Periodic Real-Time: " << (profile.allPeriodicRealTime ? "YES" : "NO") << "\n";
    if (profile.hasUtilization) {
        std::cout << "Total Utilization: " << profile.totalUtilization << "\n";
    }
    std::cout << "Deadline Pressure (avg): " << profile.avgDeadlinePressure << "\n";
    std::cout << "Simultaneous Arrivals: " << (profile.simultaneousArrivals ? "YES" : "NO") << "\n";
    std::cout << "Core Count: " << profile.coreCount << "\n";
    std::cout << "\n";

    std::cout << "PHASE 14 DECISION\n";
    std::cout << "-----------------\n";
    std::cout << "Selected Policy: " << ahs::hybridPolicyName(decision.selectedPolicy) << "\n";
    std::cout << "Real-Time Safe: " << (decision.realTimeSafe ? "YES" : "NO") << "\n";
    std::cout << "Reason: " << decision.reason << "\n";
    std::cout << "\n";

    std::cout << "PER-CORE POLICY ASSIGNMENT\n";
    std::cout << "-------------------------\n";
    std::cout << ahs::explainCorePolicyAssignment(profile, profile.coreCount);
    std::cout << "\n";

    std::cout << "DECISION FACTORS\n";
    std::cout << "----------------\n";
    for (const auto& factor : decision.factors) {
        std::cout << "  " << factor.name << " = " << factor.value << "  (" << factor.description << ")\n";
    }
    std::cout << "\n";

    std::cout << "SCHEDULABILITY ANALYSIS\n";
    std::cout << "-----------------------\n";

    ahs::SchedulabilityAnalyzer schedulability;
    const auto edfResult = schedulability.analyze(workload, ahs::RealtimePolicy::EDF);
    const auto rmResult = schedulability.analyze(workload, ahs::RealtimePolicy::RATE_MONOTONIC);

    std::cout << "EDF Analysis: " << schedulabilityLabel(edfResult) << " (" << edfResult.reason << ")\n";
    std::cout << "RM Analysis:  " << schedulabilityLabel(rmResult) << " (" << rmResult.reason << ")\n";
    std::cout << "\n";

    std::cout << "==================================================\n";
    std::cout << "EXECUTION\n";
    std::cout << "==================================================\n";

    // Use the HybridScheduler which now has per-core queue support via MultiCoreScheduler
    auto execScheduler = std::make_unique<ahs::HybridScheduler>(workload, coreCount);
    if (execScheduler->isValid()) {
        ahs::ExecutionEngine engine(workload, std::move(execScheduler), coreCount);
        const ahs::ExecutionResult result = engine.run();

        for (const auto& event : result.trace()) {
            if (event.type == ahs::EventType::CPU_IDLE) {
                std::cout << "Time " << event.startTime << "-" << event.endTime;
                if (event.coreId.has_value()) {
                    std::cout << " Core " << *event.coreId;
                }
                std::cout << " CPU_IDLE\n";
                continue;
            }
            std::cout << "Time " << event.startTime << ": ";
            if (event.coreId.has_value()) {
                std::cout << "Core " << *event.coreId << " -> ";
            }
            std::cout << "T";
            if (event.taskId.has_value()) {
                std::cout << *event.taskId;
            }
            std::cout << " " << static_cast<int>(event.type);
            std::cout << "\n";
        }

        std::cout << "\n==================================================\n";
        std::cout << "PHASE 14 EXECUTION SUMMARY\n";
        std::cout << "==================================================\n";
        std::cout << "Total simulated time: " << result.totalTime() << "\n";
        std::cout << "CPU busy time:        " << result.cpuBusyTime() << "\n";
        std::cout << "CPU idle time:        " << result.cpuIdleTime() << "\n";

        const auto& metrics = result.perCoreMetrics();
        std::cout << "Per-core utilization:\n";
        for (std::size_t i = 0; i < metrics.size(); ++i) {
            std::cout << "  Core " << i << ": busy=" << metrics[i].busyTime
                      << " idle=" << metrics[i].idleTime
                      << " util=" << metrics[i].utilization << "\n";
        }

        std::cout << "\nOverall capacity utilization "
                  << "(total busy / (time * cores)): "
                  << result.overallCapacityUtilization() << "\n\n";

        std::cout << "Task completion results:\n";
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

        std::cout << "\nDeadline results:\n";
        const ahs::DeadlineAnalyzer deadlineAnalyzer;
        const ahs::OverallDeadlineResult deadlines =
            deadlineAnalyzer.analyze(workload, result);

        for (std::size_t i = 0; i < deadlines.taskResults.size(); ++i) {
            const auto& taskResult = deadlines.taskResults[i];
            std::cout << "T" << taskResult.taskId << ": completion=";
            if (taskResult.completionTime.has_value()) {
                std::cout << *taskResult.completionTime;
            } else {
                std::cout << "not completed";
            }
            std::cout << ", " << (taskResult.metDeadline ? "MET" : "MISSED") << "\n";
        }
        std::cout << "All deadlines met: " << (deadlines.allDeadlinesMet ? "YES" : "NO") << "\n";
        std::cout << "Missed deadlines:  " << deadlines.missedCount << "\n\n";

        // Phase 14 metrics summary
        std::cout << "Phase 14 Metrics Summary:\n";
        ahs::MultiCoreMetrics phase14Metrics;
        phase14Metrics.setTotalTaskCount(static_cast<int>(workload.taskCount()));
        phase14Metrics.setTotalBusyTime(result.cpuBusyTime());
        phase14Metrics.setTotalIdleTime(result.cpuIdleTime());

        // Count per-core metrics from the actual execution trace:
        //   taskCount  - distinct tasks dispatched on the core (first CPU_STARTED)
        //   contextSwitches - CPU dispatch events on the core
        //   quantumExpirations - preemption events on the core
        std::vector<int> tasksPerCore(result.coreCount(), 0);
        std::vector<int> contextSwitchesPerCore(result.coreCount(), 0);
        std::vector<int> quantumExpirationsPerCore(result.coreCount(), 0);
        std::vector<std::set<int>> seenTasksPerCore(result.coreCount());
        for (const auto& event : result.trace()) {
            if (!event.coreId.has_value()) {
                continue;
            }
            const std::size_t cid = static_cast<std::size_t>(*event.coreId);
            if (cid >= result.coreCount()) {
                continue;
            }
            if (event.type == ahs::EventType::CPU_STARTED) {
                contextSwitchesPerCore[cid]++;
                if (event.taskId.has_value()) {
                    const int taskId = *event.taskId;
                    if (seenTasksPerCore[cid].insert(taskId).second) {
                        tasksPerCore[cid]++;
                    }
                }
            } else if (event.type == ahs::EventType::PREEMPTED) {
                quantumExpirationsPerCore[cid]++;
            }
        }

        // Add per-core metrics from the execution result
        const auto& perCore = result.perCoreMetrics();
        for (std::size_t i = 0; i < perCore.size() && i < static_cast<std::size_t>(coreCount); ++i) {
            ahs::PerCoreMetrics pc;
            pc.coreId = i;
            pc.busyTime = perCore[i].busyTime;
            pc.idleTime = perCore[i].idleTime;
            pc.utilization = perCore[i].utilization;
            pc.taskCount = tasksPerCore[i];
            pc.quantumExpirations = quantumExpirationsPerCore[i];
            pc.contextSwitches = contextSwitchesPerCore[i];
            phase14Metrics.addCore(pc);
        }
        std::cout << phase14Metrics.summary();
    } else {
        std::cout << "Phase 14 execution failed: " << execScheduler->getDecision().reason << "\n";
    }
}

// Phase 15: adaptive multi-core load balancing + task migration + work
// stealing. Uses the same Workload -> analysis/decision -> per-core queue ->
// scheduler -> execution -> completion/deadline -> metrics flow as Phase 14,
// with the ExecutionEngine's adaptive balancing layer enabled so real
// per-core ready queues are balanced and stolen from during the run.
static void runWithPhase15(const ahs::Workload& workload, std::size_t coreCount) {
    std::cout << "==================================================\n";
    std::cout << "AHS-RTOS PHASE 15 ADAPTIVE LOAD BALANCING\n";
    std::cout << "==================================================\n";

    ahs::HybridScheduler scheduler(workload, coreCount);

    if (!scheduler.isValid()) {
        std::cout << "Phase 15 decision failed: " << scheduler.getDecision().reason << "\n";
        return;
    }

    const auto& decision = scheduler.getDecision();
    const auto& profile = scheduler.getProfile();

    std::cout << "AHS-RTOS WORKLOAD\n";
    std::cout << "==================================================\n";
    std::cout << "Tasks: " << profile.taskCount << "\n";
    std::cout << "Total CPU Execution: " << profile.totalCpuExecution << "\n";
    std::cout << "Total I/O Execution: " << profile.totalIoExecution << "\n";
    if (profile.cpuIoRatio.has_value()) {
        std::cout << "CPU/I/O Ratio: " << *profile.cpuIoRatio << "\n";
    }
    std::cout << "Real-Time Present: " << (profile.realTimePresent ? "YES" : "NO") << "\n";
    if (profile.hasUtilization) {
        std::cout << "Total Utilization: " << profile.totalUtilization << "\n";
    }
    std::cout << "Core Count: " << profile.coreCount << "\n";
    std::cout << "\n";

    std::cout << "PHASE 15 DECISION\n";
    std::cout << "-----------------\n";
    std::cout << "Selected Policy: " << ahs::hybridPolicyName(decision.selectedPolicy) << "\n";
    std::cout << "Real-Time Safe: " << (decision.realTimeSafe ? "YES" : "NO") << "\n";
    std::cout << "Reason: " << decision.reason << "\n";
    std::cout << "\n";

    std::cout << "BALANCING CONFIGURATION\n";
    std::cout << "-----------------------\n";
    std::cout << "Mode:              adaptive load balancing + work stealing\n";
    std::cout << "Per-core queues:   READY tasks placed into real per-core queues\n";
    std::cout << "Initial placement: task ID round-robin (taskId % cores)\n";
    std::cout << "Load measure:      queued READY tasks' remaining CPU time\n";
    std::cout << "Imbalance rule:    maxLoad - minLoad > 0.25 * maxLoad\n";
    std::cout << "Migration rule:    migrate only if the move does not overshoot\n";
    std::cout << "                   the load difference (blocks ping-pong)\n";
    std::cout << "Stealing rule:     a free core with an empty queue steals from the\n";
    std::cout << "                   most loaded non-empty core\n";
    std::cout << "\n";

    std::cout << "==================================================\n";
    std::cout << "EXECUTION\n";
    std::cout << "==================================================\n";

    auto execScheduler = std::make_unique<ahs::HybridScheduler>(workload, coreCount);
    if (execScheduler->isValid()) {
        ahs::ExecutionEngine engine(workload, std::move(execScheduler), coreCount,
                                    /* enableAdaptiveBalancing = */ true);
        const ahs::ExecutionResult result = engine.run();

        for (const auto& event : result.trace()) {
            if (event.type == ahs::EventType::CPU_IDLE) {
                std::cout << "Time " << event.startTime << "-" << event.endTime;
                if (event.coreId.has_value()) {
                    std::cout << " Core " << *event.coreId;
                }
                std::cout << " CPU_IDLE\n";
                continue;
            }

            std::cout << "Time " << event.startTime << ": ";
            if (event.coreId.has_value()) {
                std::cout << "Core " << *event.coreId << " -> ";
            }
            std::cout << "T";
            if (event.taskId.has_value()) {
                std::cout << *event.taskId;
            }
            std::cout << " " << eventName(event.type);
            if (event.targetCoreId.has_value()) {
                std::cout << " -> Core " << *event.targetCoreId;
            }
            std::cout << "\n";
        }

        std::cout << "\n==================================================\n";
        std::cout << "PHASE 15 EXECUTION SUMMARY\n";
        std::cout << "==================================================\n";
        std::cout << "Total simulated time: " << result.totalTime() << "\n";
        std::cout << "CPU busy time:        " << result.cpuBusyTime() << "\n";
        std::cout << "CPU idle time:        " << result.cpuIdleTime() << "\n";

        const auto& metrics = result.perCoreMetrics();
        std::cout << "Per-core utilization:\n";
        for (std::size_t i = 0; i < metrics.size(); ++i) {
            std::cout << "  Core " << i << ": busy=" << metrics[i].busyTime
                      << " idle=" << metrics[i].idleTime
                      << " util=" << metrics[i].utilization << "\n";
        }

        std::cout << "\nOverall capacity utilization "
                  << "(total busy / (time * cores)): "
                  << result.overallCapacityUtilization() << "\n\n";

        std::cout << "Task completion results:\n";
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

        std::cout << "\nDeadline results:\n";
        const ahs::DeadlineAnalyzer deadlineAnalyzer;
        const ahs::OverallDeadlineResult deadlines =
            deadlineAnalyzer.analyze(workload, result);

        for (std::size_t i = 0; i < deadlines.taskResults.size(); ++i) {
            const auto& taskResult = deadlines.taskResults[i];
            std::cout << "T" << taskResult.taskId << ": completion=";
            if (taskResult.completionTime.has_value()) {
                std::cout << *taskResult.completionTime;
            } else {
                std::cout << "not completed";
            }
            std::cout << ", " << (taskResult.metDeadline ? "MET" : "MISSED") << "\n";
        }
        std::cout << "All deadlines met: " << (deadlines.allDeadlinesMet ? "YES" : "NO") << "\n";
        std::cout << "Missed deadlines:  " << deadlines.missedCount << "\n\n";

        // Phase 15 metrics: per-core execution from the real result plus
        // migration/stealing counts from the actual queue operations.
        std::cout << "Phase 15 Metrics Summary:\n";
        ahs::MultiCoreMetrics phase15Metrics;
        phase15Metrics.setTotalTaskCount(static_cast<int>(workload.taskCount()));
        phase15Metrics.setTotalBusyTime(result.cpuBusyTime());
        phase15Metrics.setTotalIdleTime(result.cpuIdleTime());

        std::vector<int> tasksPerCore(result.coreCount(), 0);
        std::vector<int> contextSwitchesPerCore(result.coreCount(), 0);
        std::vector<int> quantumExpirationsPerCore(result.coreCount(), 0);
        std::vector<std::set<int>> seenTasksPerCore(result.coreCount());
        for (const auto& event : result.trace()) {
            if (!event.coreId.has_value()) {
                continue;
            }
            const std::size_t cid = static_cast<std::size_t>(*event.coreId);
            if (cid >= result.coreCount()) {
                continue;
            }
            if (event.type == ahs::EventType::CPU_STARTED) {
                contextSwitchesPerCore[cid]++;
                if (event.taskId.has_value()) {
                    const int taskId = *event.taskId;
                    if (seenTasksPerCore[cid].insert(taskId).second) {
                        tasksPerCore[cid]++;
                    }
                }
            } else if (event.type == ahs::EventType::PREEMPTED) {
                quantumExpirationsPerCore[cid]++;
            }
        }

        const auto& perCore = result.perCoreMetrics();
        const auto& migPerCore = result.migrationsPerCore();
        const auto& stealPerCore = result.stealsPerCore();
        for (std::size_t i = 0;
             i < perCore.size() && i < static_cast<std::size_t>(coreCount);
             ++i) {
            ahs::PerCoreMetrics pc;
            pc.coreId = i;
            pc.busyTime = perCore[i].busyTime;
            pc.idleTime = perCore[i].idleTime;
            pc.utilization = perCore[i].utilization;
            pc.taskCount = tasksPerCore[i];
            pc.quantumExpirations = quantumExpirationsPerCore[i];
            pc.contextSwitches = contextSwitchesPerCore[i];
            pc.migrations = (i < migPerCore.size()) ? migPerCore[i] : 0;
            pc.steals = (i < stealPerCore.size()) ? stealPerCore[i] : 0;
            phase15Metrics.addCore(pc);
        }
        std::cout << phase15Metrics.summary();
        for (const auto& pc : phase15Metrics.perCore()) {
            std::cout << "  Core " << pc.coreId << ": migrations-in=" << pc.migrations
                      << " steals-in=" << pc.steals << "\n";
        }
        std::cout << "  total migrations: " << result.totalMigrations() << "\n";
        std::cout << "  total steals:     " << result.totalSteals() << "\n\n";

        std::cout << "BALANCING DECISIONS\n";
        std::cout << "-------------------\n";
        const auto& decisions = result.balancingDecisions();
        if (decisions.empty() && result.coreCount() < 2) {
            std::cout << "(none - adaptive balancing requires at least 2 cores; "
                         "single-core execution is unchanged)\n";
        } else if (decisions.empty()) {
            std::cout << "(none - workload was balanced; no migration or stealing "
                         "was beneficial)\n";
        }
        for (const auto& decisionLine : decisions) {
            std::cout << decisionLine << "\n";
        }
    } else {
        std::cout << "Phase 15 execution failed: " << execScheduler->getDecision().reason << "\n";
    }
}

static void runWithPhase16(const ahs::Workload& workload, std::size_t coreCount) {
    std::cout << "==================================================\n";
    std::cout << "AHS-RTOS PHASE 16 GLOBAL MULTIPROCESSOR SCHEDULING (G-EDF)\n";
    std::cout << "==================================================\n";

    ahs::HybridScheduler scheduler(workload, coreCount);

    if (!scheduler.isValid()) {
        std::cout << "Phase 16 decision failed: " << scheduler.getDecision().reason << "\n";
        return;
    }

    const auto& profile = scheduler.getProfile();

    std::cout << "AHS-RTOS WORKLOAD\n";
    std::cout << "==================================================\n";
    std::cout << "Tasks: " << profile.taskCount << "\n";
    std::cout << "Total CPU Execution: " << profile.totalCpuExecution << "\n";
    std::cout << "Total I/O Execution: " << profile.totalIoExecution << "\n";
    if (profile.cpuIoRatio.has_value()) {
        std::cout << "CPU/I/O Ratio: " << *profile.cpuIoRatio << "\n";
    }
    std::cout << "Real-Time Present: " << (profile.realTimePresent ? "YES" : "NO") << "\n";
    if (profile.hasUtilization) {
        std::cout << "Total Utilization: " << profile.totalUtilization << "\n";
    }
    std::cout << "Core Count: " << profile.coreCount << "\n";
    std::cout << "\n";

    std::cout << "GLOBAL SCHEDULING CONFIGURATION\n";
    std::cout << "-------------------------------\n";
    std::cout << "Policy:           G-EDF (global earliest deadline first)\n";
    std::cout << "Ready queue:      one shared global queue for all cores\n";
    std::cout << "Absolute deadline: arrival time + relative deadline\n";
    std::cout << "Tie-break:        earliest arrival, then lowest task ID\n";
    std::cout << "Selection rule:   every free core draws from the global queue;\n";
    std::cout << "                  a task runs on at most one core at a time\n";
    std::cout << "Migration rule:   a task resumes on any core; resuming on a\n";
    std::cout << "                  different core is a real global migration\n";
    std::cout << "\n";

    std::cout << "==================================================\n";
    std::cout << "EXECUTION\n";
    std::cout << "==================================================\n";

    auto execScheduler = std::make_unique<ahs::EDFScheduler>();
    ahs::ExecutionEngine engine(
        workload, std::move(execScheduler), coreCount,
        /* enableAdaptiveBalancing = */ false,
        /* imbalanceThreshold = */ 0.25,
        /* enableGlobalScheduling = */ true);
    const ahs::ExecutionResult result = engine.run();

    for (const auto& event : result.trace()) {
        if (event.type == ahs::EventType::CPU_IDLE) {
            std::cout << "Time " << event.startTime << "-" << event.endTime;
            if (event.coreId.has_value()) {
                std::cout << " Core " << *event.coreId;
            }
            std::cout << " CPU_IDLE\n";
            continue;
        }

        std::cout << "Time " << event.startTime << ": ";
        if (event.coreId.has_value()) {
            std::cout << "Core " << *event.coreId << " -> ";
        }
        std::cout << "T";
        if (event.taskId.has_value()) {
            std::cout << *event.taskId;
        }
        std::cout << " " << eventName(event.type);
        if (event.targetCoreId.has_value()) {
            std::cout << " -> Core " << *event.targetCoreId;
        }
        std::cout << "\n";
    }

    std::cout << "\n==================================================\n";
    std::cout << "PHASE 16 EXECUTION SUMMARY\n";
    std::cout << "==================================================\n";
    std::cout << "Total simulated time: " << result.totalTime() << "\n";
    std::cout << "CPU busy time:        " << result.cpuBusyTime() << "\n";
    std::cout << "CPU idle time:        " << result.cpuIdleTime() << "\n";

    const auto& metrics = result.perCoreMetrics();
    std::cout << "Per-core utilization:\n";
    for (std::size_t i = 0; i < metrics.size(); ++i) {
        std::cout << "  Core " << i << ": busy=" << metrics[i].busyTime
                  << " idle=" << metrics[i].idleTime
                  << " util=" << metrics[i].utilization << "\n";
    }

    std::cout << "\nOverall capacity utilization "
              << "(total busy / (time * cores)): "
              << result.overallCapacityUtilization() << "\n";

    std::cout << "Global ready queue statistics:\n";
    std::cout << "  max simultaneous READY tasks:  "
              << result.globalQueueMaxLength() << "\n";
    std::cout << "  total tasks enqueued:          "
              << result.globalQueueTotalEnqueues() << "\n\n";

    std::cout << "Task completion results:\n";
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

    std::cout << "\nDeadline results:\n";
    const ahs::DeadlineAnalyzer deadlineAnalyzer;
    const ahs::OverallDeadlineResult deadlines =
        deadlineAnalyzer.analyze(workload, result);

    for (std::size_t i = 0; i < deadlines.taskResults.size(); ++i) {
        const auto& taskResult = deadlines.taskResults[i];
        std::cout << "T" << taskResult.taskId << ": completion=";
        if (taskResult.completionTime.has_value()) {
            std::cout << *taskResult.completionTime;
        } else {
            std::cout << "not completed";
        }
        std::cout << ", " << (taskResult.metDeadline ? "MET" : "MISSED") << "\n";
    }
    std::cout << "All deadlines met: " << (deadlines.allDeadlinesMet ? "YES" : "NO") << "\n";
    std::cout << "Missed deadlines:  " << deadlines.missedCount << "\n\n";

    // Phase 16 metrics: per-core execution from the real result plus
    // migration counts from the actual global-queue transfers.
    std::cout << "Phase 16 Metrics Summary:\n";
    ahs::MultiCoreMetrics phase16Metrics;
    phase16Metrics.setTotalTaskCount(static_cast<int>(workload.taskCount()));
    phase16Metrics.setTotalBusyTime(result.cpuBusyTime());
    phase16Metrics.setTotalIdleTime(result.cpuIdleTime());

    std::vector<int> tasksPerCore(result.coreCount(), 0);
    std::vector<int> contextSwitchesPerCore(result.coreCount(), 0);
    std::vector<int> quantumExpirationsPerCore(result.coreCount(), 0);
    std::vector<std::set<int>> seenTasksPerCore(result.coreCount());
    for (const auto& event : result.trace()) {
        if (!event.coreId.has_value()) {
            continue;
        }
        const std::size_t cid = static_cast<std::size_t>(*event.coreId);
        if (cid >= result.coreCount()) {
            continue;
        }
        if (event.type == ahs::EventType::CPU_STARTED) {
            contextSwitchesPerCore[cid]++;
            if (event.taskId.has_value()) {
                const int taskId = *event.taskId;
                if (seenTasksPerCore[cid].insert(taskId).second) {
                    tasksPerCore[cid]++;
                }
            }
        } else if (event.type == ahs::EventType::PREEMPTED) {
            quantumExpirationsPerCore[cid]++;
        }
    }

    const auto& perCore = result.perCoreMetrics();
    const auto& migPerCore = result.migrationsPerCore();
    for (std::size_t i = 0;
         i < perCore.size() && i < static_cast<std::size_t>(coreCount);
         ++i) {
        ahs::PerCoreMetrics pc;
        pc.coreId = i;
        pc.busyTime = perCore[i].busyTime;
        pc.idleTime = perCore[i].idleTime;
        pc.utilization = perCore[i].utilization;
        pc.taskCount = tasksPerCore[i];
        pc.quantumExpirations = quantumExpirationsPerCore[i];
        pc.contextSwitches = contextSwitchesPerCore[i];
        pc.migrations = (i < migPerCore.size()) ? migPerCore[i] : 0;
        pc.steals = 0;
        phase16Metrics.addCore(pc);
    }
    std::cout << phase16Metrics.summary();
    for (const auto& pc : phase16Metrics.perCore()) {
        std::cout << "  Core " << pc.coreId << ": migrations-in=" << pc.migrations
                  << " steals-in=" << pc.steals << "\n";
    }
    std::cout << "  total migrations: " << result.totalMigrations() << "\n";
    std::cout << "  total steals:     " << result.totalSteals() << "\n\n";

    std::cout << "GLOBAL SCHEDULING DECISIONS\n";
    std::cout << "---------------------------\n";
    const auto& decisions = result.globalDecisions();
    if (decisions.empty()) {
        std::cout << "(none - no tasks ever became READY)\n";
    }
    for (const auto& decisionLine : decisions) {
        std::cout << decisionLine << "\n";
    }

    // Independent head-to-head comparison: Phase 15 (partitioned per-core
    // queues + adaptive balancing + stealing) vs Phase 16 (global G-EDF),
    // both on the SAME workload and core count. The Phase 15 engine uses
    // the HybridScheduler with the adaptive layer; the Phase 16 engine uses
    // the EDFScheduler with the global layer.
    std::cout << "\nCOMPARISON: PHASE 15 (PARTITIONED + STEALING) vs PHASE 16 (GLOBAL G-EDF)\n";
    std::cout << "---------------------------------------------------------------------------\n";

    bool partitionedAvailable = true;
    std::string partitionedReason;
    ahs::ExecutionResult partitionedResult;
    {
        auto partitionedScheduler =
            std::make_unique<ahs::HybridScheduler>(workload, coreCount);
        if (!partitionedScheduler->isValid()) {
            partitionedAvailable = false;
            partitionedReason = partitionedScheduler->getDecision().reason;
        } else {
            ahs::ExecutionEngine partitionedEngine(
                workload, std::move(partitionedScheduler), coreCount,
                /* enableAdaptiveBalancing = */ true);
            partitionedResult = partitionedEngine.run();
        }
    }

    if (partitionedAvailable) {
        const ahs::OverallDeadlineResult partitionedDeadlines =
            deadlineAnalyzer.analyze(workload, partitionedResult);
        std::cout << "Partitioned + stealing:\n";
        std::cout << "  total time: " << partitionedResult.totalTime()
                  << "    busy: " << partitionedResult.cpuBusyTime()
                  << "    idle: " << partitionedResult.cpuIdleTime()
                  << "    capacity util: "
                  << partitionedResult.overallCapacityUtilization() << "\n";
        std::cout << "  migrations: " << partitionedResult.totalMigrations()
                  << "    steals: " << partitionedResult.totalSteals()
                  << "    missed deadlines: "
                  << partitionedDeadlines.missedCount
                  << "    all completed: "
                  << (partitionedResult.allCompleted() ? "YES" : "NO") << "\n";
    } else {
        std::cout << "Partitioned + stealing: unavailable ("
                  << partitionedReason << ")\n";
    }

    std::cout << "Global G-EDF:\n";
    std::cout << "  total time: " << result.totalTime()
              << "    busy: " << result.cpuBusyTime()
              << "    idle: " << result.cpuIdleTime()
              << "    capacity util: "
              << result.overallCapacityUtilization() << "\n";
    std::cout << "  migrations: " << result.totalMigrations()
              << "    steals: " << result.totalSteals()
              << "    missed deadlines: " << deadlines.missedCount
              << "    all completed: " << (result.allCompleted() ? "YES" : "NO") << "\n";
}

static void runWithPhase17(const ahs::Workload& workload,
    std::size_t coreCount) {
    std::cout << "==================================================\n";
    std::cout << "AHS-RTOS PHASE 17 GLOBAL G-EDF SCHEDULABILITY ANALYSIS\n";
    std::cout << "AND FEASIBILITY VERIFICATION\n";
    std::cout << "==================================================\n";

    if (workload.taskCount() == 0) {
        std::cout
            << "\nFEASIBILITY VERIFICATION "
            << "(analysis vs execution)\n";

        std::cout
            << "-----------------------------------------------\n";

        std::cout
            << "Analytical verdict: PASS - "
            << "empty workload is trivially schedulable\n";

        std::cout
            << "Execution (G-EDF on "
            << coreCount
            << " processors): "
            << "all deadlines met = YES, missed = 0\n";

        std::cout
            << "Result: VERIFIED - empty workload requires no CPU "
            << "execution and has no deadlines\n";

        return;
    }

    // ------------------------------------------------------------
    // NORMAL NON-EMPTY PHASE 17 WORKLOAD
    // ------------------------------------------------------------

    ahs::HybridScheduler scheduler(workload, coreCount);

    if (!scheduler.isValid()) {
        std::cout
            << "Phase 17 decision failed: "
            << scheduler.getDecision().reason
            << "\n";

        return;
    }

    const auto& profile = scheduler.getProfile();

    std::cout << "AHS-RTOS WORKLOAD\n";
    std::cout << "==================================================\n";
    std::cout << "Tasks: " << profile.taskCount << "\n";
    std::cout << "Total CPU Execution: " << profile.totalCpuExecution << "\n";
    std::cout << "Total I/O Execution: " << profile.totalIoExecution << "\n";
    if (profile.cpuIoRatio.has_value()) {
        std::cout << "CPU/I/O Ratio: " << *profile.cpuIoRatio << "\n";
    }
    std::cout << "Real-Time Present: " << (profile.realTimePresent ? "YES" : "NO") << "\n";
    if (profile.hasUtilization) {
        std::cout << "Total Utilization: " << profile.totalUtilization << "\n";
    }
    std::cout << "Core Count: " << profile.coreCount << "\n";
    std::cout << "\n";

    std::cout << "PHASE 17 SCHEDULABILITY ANALYSIS (G-EDF on " << coreCount
              << " processors)\n";
    std::cout << "--------------------------------------------------------\n";

    const ahs::UtilizationAnalyzer utilizationAnalyzer(
        static_cast<double>(coreCount));
    const ahs::UtilizationResult utilization =
        utilizationAnalyzer.analyze(workload);
    if (utilization.valid) {
        double maxUtilization = 0.0;
        std::cout << "Per-task utilization (u = CPU requirement / period):\n";
        for (const auto& entry : utilization.perTask) {
            std::cout << "  T" << entry.taskId << ": u=" << entry.utilization << "\n";
            maxUtilization = std::max(maxUtilization, entry.utilization);
        }
        std::cout << "Total utilization U: " << utilization.totalUtilization << "\n";
        std::cout << "Processor count m: " << coreCount << "\n";
        std::cout << "Maximum task utilization u_max: " << maxUtilization << "\n";
        if (utilization.exceedsCapacity) {
            std::cout << "Necessary condition: U > m (" << utilization.totalUtilization
                      << " > " << utilization.capacity << ") - VIOLATED\n";
        } else {
            std::cout << "Necessary condition: U <= m (" << utilization.totalUtilization
                      << " <= " << utilization.capacity << ") - SATISFIED\n";
        }
    } else {
        std::cout << "Utilization analysis unavailable: " << utilization.reason << "\n";
    }

    const ahs::GlobalSchedulabilityAnalyzer globalAnalyzer;
    const ahs::AnalysisResult analysis =
        globalAnalyzer.analyze(workload, coreCount);

    std::cout << "G-EDF capacity bound (m - (m-1)*u_max): " << analysis.bound << "\n";
    std::cout << "Verdict: " << schedulabilityLabel(analysis) << " - "
              << analysis.reason << "\n";

    const ahs::EDFAnalyzer edfAnalyzer;
    const ahs::AnalysisResult edfReference = edfAnalyzer.analyze(workload);
    std::cout << "Single-CPU EDF reference: " << schedulabilityLabel(edfReference)
              << " - " << edfReference.reason
              << " (G-EDF on one processor is exactly EDF)\n";
    std::cout << "\n";

    std::cout << "==================================================\n";
    std::cout << "EXECUTION (G-EDF on " << coreCount << " processors)\n";
    std::cout << "==================================================\n";

    auto execScheduler = std::make_unique<ahs::EDFScheduler>();
    ahs::ExecutionEngine engine(
        workload, std::move(execScheduler), coreCount,
        /* enableAdaptiveBalancing = */ false,
        /* imbalanceThreshold = */ 0.25,
        /* enableGlobalScheduling = */ true);
    const ahs::ExecutionResult result = engine.run();

    for (const auto& event : result.trace()) {
        if (event.type == ahs::EventType::CPU_IDLE) {
            std::cout << "Time " << event.startTime << "-" << event.endTime;
            if (event.coreId.has_value()) {
                std::cout << " Core " << *event.coreId;
            }
            std::cout << " CPU_IDLE\n";
            continue;
        }

        std::cout << "Time " << event.startTime << ": ";
        if (event.coreId.has_value()) {
            std::cout << "Core " << *event.coreId << " -> ";
        }
        std::cout << "T";
        if (event.taskId.has_value()) {
            std::cout << *event.taskId;
        }
        std::cout << " " << eventName(event.type);
        if (event.targetCoreId.has_value()) {
            std::cout << " -> Core " << *event.targetCoreId;
        }
        std::cout << "\n";
    }

    std::cout << "\n==================================================\n";
    std::cout << "PHASE 17 EXECUTION SUMMARY\n";
    std::cout << "==================================================\n";
    std::cout << "Total simulated time: " << result.totalTime() << "\n";
    std::cout << "CPU busy time:        " << result.cpuBusyTime() << "\n";
    std::cout << "CPU idle time:        " << result.cpuIdleTime() << "\n";

    const auto& metrics = result.perCoreMetrics();
    std::cout << "Per-core utilization:\n";
    for (std::size_t i = 0; i < metrics.size(); ++i) {
        std::cout << "  Core " << i << ": busy=" << metrics[i].busyTime
                  << " idle=" << metrics[i].idleTime
                  << " util=" << metrics[i].utilization << "\n";
    }

    std::cout << "\nOverall capacity utilization "
              << "(total busy / (time * cores)): "
              << result.overallCapacityUtilization() << "\n";

    std::cout << "Global ready queue statistics:\n";
    std::cout << "  max simultaneous READY tasks:  "
              << result.globalQueueMaxLength() << "\n";
    std::cout << "  total tasks enqueued:          "
              << result.globalQueueTotalEnqueues() << "\n\n";

    std::cout << "Task completion results:\n";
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

    std::cout << "\nDeadline results:\n";
    const ahs::DeadlineAnalyzer deadlineAnalyzer;
    const ahs::OverallDeadlineResult deadlines =
        deadlineAnalyzer.analyze(workload, result);

    for (std::size_t i = 0; i < deadlines.taskResults.size(); ++i) {
        const auto& taskResult = deadlines.taskResults[i];
        std::cout << "T" << taskResult.taskId << ": completion=";
        if (taskResult.completionTime.has_value()) {
            std::cout << *taskResult.completionTime;
        } else {
            std::cout << "not completed";
        }
        std::cout << ", " << (taskResult.metDeadline ? "MET" : "MISSED") << "\n";
    }
    std::cout << "All deadlines met: " << (deadlines.allDeadlinesMet ? "YES" : "NO") << "\n";
    std::cout << "Missed deadlines:  " << deadlines.missedCount << "\n\n";

    std::cout << "Phase 17 Metrics Summary:\n";
    ahs::MultiCoreMetrics phase17Metrics;
    phase17Metrics.setTotalTaskCount(static_cast<int>(workload.taskCount()));
    phase17Metrics.setTotalBusyTime(result.cpuBusyTime());
    phase17Metrics.setTotalIdleTime(result.cpuIdleTime());

    std::vector<int> tasksPerCore(result.coreCount(), 0);
    std::vector<int> contextSwitchesPerCore(result.coreCount(), 0);
    std::vector<int> quantumExpirationsPerCore(result.coreCount(), 0);
    std::vector<std::set<int>> seenTasksPerCore(result.coreCount());
    for (const auto& event : result.trace()) {
        if (!event.coreId.has_value()) {
            continue;
        }
        const std::size_t cid = static_cast<std::size_t>(*event.coreId);
        if (cid >= result.coreCount()) {
            continue;
        }
        if (event.type == ahs::EventType::CPU_STARTED) {
            contextSwitchesPerCore[cid]++;
            if (event.taskId.has_value()) {
                const int taskId = *event.taskId;
                if (seenTasksPerCore[cid].insert(taskId).second) {
                    tasksPerCore[cid]++;
                }
            }
        } else if (event.type == ahs::EventType::PREEMPTED) {
            quantumExpirationsPerCore[cid]++;
        }
    }

    const auto& perCore = result.perCoreMetrics();
    const auto& migPerCore = result.migrationsPerCore();
    for (std::size_t i = 0;
         i < perCore.size() && i < static_cast<std::size_t>(coreCount);
         ++i) {
        ahs::PerCoreMetrics pc;
        pc.coreId = i;
        pc.busyTime = perCore[i].busyTime;
        pc.idleTime = perCore[i].idleTime;
        pc.utilization = perCore[i].utilization;
        pc.taskCount = tasksPerCore[i];
        pc.quantumExpirations = quantumExpirationsPerCore[i];
        pc.contextSwitches = contextSwitchesPerCore[i];
        pc.migrations = (i < migPerCore.size()) ? migPerCore[i] : 0;
        pc.steals = 0;
        phase17Metrics.addCore(pc);
    }
    std::cout << phase17Metrics.summary();
    for (const auto& pc : phase17Metrics.perCore()) {
        std::cout << "  Core " << pc.coreId << ": migrations-in=" << pc.migrations
                  << " steals-in=" << pc.steals << "\n";
    }
    std::cout << "  total migrations: " << result.totalMigrations() << "\n";
    std::cout << "  total steals:     " << result.totalSteals() << "\n\n";

    std::cout << "GLOBAL SCHEDULING DECISIONS\n";
    std::cout << "---------------------------\n";
    const auto& decisions = result.globalDecisions();
    if (decisions.empty()) {
        std::cout << "(none - no tasks ever became READY)\n";
    }
    for (const auto& decisionLine : decisions) {
        std::cout << decisionLine << "\n";
    }

    std::cout << "\nFEASIBILITY VERIFICATION (analysis vs execution)\n";
    std::cout << "-----------------------------------------------\n";
    std::cout << "Analytical verdict: " << schedulabilityLabel(analysis) << " - "
              << analysis.reason << "\n";
    std::cout << "Execution (G-EDF on " << coreCount << " processors): all deadlines met = "
              << (deadlines.allDeadlinesMet ? "YES" : "NO")
              << ", missed = " << deadlines.missedCount << "\n";

    if (analysis.status == ahs::SchedulabilityStatus::SCHEDULABLE) {
        if (deadlines.allDeadlinesMet) {
            std::cout << "Result: VERIFIED - the workload is proven schedulable and "
                         "G-EDF met all deadlines in simulation\n";
        } else {
            std::cout << "Result: DISCREPANCY - analysis proved schedulability but "
                         "execution missed deadlines; investigation required\n";
        }
    } else if (analysis.status == ahs::SchedulabilityStatus::NOT_SCHEDULABLE) {
        if (!deadlines.allDeadlinesMet) {
            std::cout << "Result: VERIFIED - the workload is proven infeasible and "
                         "G-EDF missed deadlines in simulation\n";
        } else {
            std::cout << "Result: CONSISTENT - the analysis proves worst-case "
                         "infeasibility of the periodic model; this one-shot instance "
                         "met all deadlines\n";
        }
    } else if (analysis.status == ahs::SchedulabilityStatus::NOT_PROVEN) {
        if (deadlines.allDeadlinesMet) {
            std::cout << "Result: CONSISTENT - the sufficient test could not prove "
                         "schedulability, but G-EDF met all deadlines in simulation\n";
        } else {
            std::cout << "Result: CONSISTENT - the sufficient test could not prove "
                         "schedulability and execution missed deadlines\n";
        }
    } else {
        std::cout << "Result: analysis did not apply (invalid input); no "
                     "feasibility comparison\n";
    }
}

// Resolves a task in the workload by its ID. The deadline analysis reports
// both the Task-model relative deadline and the absolute deadline
// (arrival + relative deadline) that completion is compared against; both
// values must always come from the Task object itself, never a copy.
static const ahs::Task* findTask(const ahs::Workload& workload, int taskId) {
    for (const auto& task : workload) {
        if (task.getId() == taskId) {
            return &task;
        }
    }
    return nullptr;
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

    std::cout << "\n==================================================\n";
    std::cout << "REAL-TIME RESPONSE-TIME ANALYSIS\n";
    std::cout << "==================================================\n";
    std::cout << "Scheduler/Policy: RM (rate-monotonic fixed priority)\n\n";

    const ahs::RMAnalyzer rmAnalyzer;
    const ahs::ResponseTimeResult responseTimes =
        rmAnalyzer.analyzeResponseTimes(workload);

    if (!responseTimes.valid) {
        std::cout << "Analysis failed: " << responseTimes.reason << "\n";
    } else if (responseTimes.tasks.empty()) {
        std::cout << "No tasks to analyze.\n";
        std::cout << "Overall:\n";
        std::cout << "Schedulable: YES\n";
    } else {
        for (const auto& taskResult : responseTimes.tasks) {
            std::cout << "Task: " << taskResult.taskId << "\n";
            std::cout << "Execution: " << taskResult.executionRequirement
                      << "\n";
            std::cout << "Period: " << taskResult.period << "\n";
            std::cout << "Deadline: " << taskResult.deadline << "\n";
            if (taskResult.schedulable) {
                std::cout << "Response Time: " << taskResult.responseTime
                          << "\n";
                std::cout << "Status: SCHEDULABLE\n";
            } else {
                std::cout << "Response Time: exceeds deadline (no finite "
                             "bound)\n";
                std::cout << "Status: NOT SCHEDULABLE (" << taskResult.reason
                          << ")\n";
            }
            std::cout << "\n";
        }
        std::cout << "Overall:\n";
        std::cout << "Schedulable: "
                  << (responseTimes.schedulable() ? "YES" : "NO") << "\n";
        std::cout << "Note: the response time is a formal worst-case bound "
                     "for a single CPU under\n";
        std::cout << "RM with synchronous periodic release (first job at "
                     "t=0) and CPU execution\n";
        std::cout << "only; it is not the simulated completion time and is "
                     "not a multi-core\n";
        std::cout << "guarantee.\n";
    }

    const ahs::DeadlineAnalyzer deadlineAnalyzer;
    const ahs::OverallDeadlineResult deadlines =
        deadlineAnalyzer.analyze(workload, result);

    std::cout << "\nDeadline Analysis:\n";
    for (std::size_t i = 0; i < deadlines.taskResults.size(); ++i) {
        const auto& taskResult = deadlines.taskResults[i];
        std::cout << "T" << taskResult.taskId << ":\n";
        std::cout << "Completion: ";
        if (taskResult.completionTime.has_value()) {
            std::cout << *taskResult.completionTime;
        } else {
            std::cout << "not completed";
        }
        std::cout << "\n";
        std::cout << "Deadline: " << taskResult.deadline << "\n";
        if (const ahs::Task* task = findTask(workload, taskResult.taskId)) {
            std::cout << "  (relative deadline " << task->getDeadline()
                      << " + arrival " << task->getArrivalTime()
                      << " = absolute deadline " << taskResult.deadline << ")\n";
        }
        std::cout << "Status: "
                  << (taskResult.metDeadline ? "MET" : "MISSED") << "\n";
    }

    std::cout << "\nOverall:\n";
    std::cout << "All deadlines met: "
              << (deadlines.allDeadlinesMet ? "YES" : "NO") << "\n";
    std::cout << "Missed deadlines:  " << deadlines.missedCount << "\n";
}

static void printTraceEvent(const ahs::TraceEvent& event, bool showCores) {
    if (event.type == ahs::EventType::CPU_IDLE) {
        std::cout << "Time " << event.startTime << "-" << event.endTime
                  << ": ";
        if (showCores && event.coreId.has_value()) {
            std::cout << "Core " << *event.coreId << " ";
        }
        std::cout << "CPU_IDLE\n";
        return;
    }

    std::cout << "Time " << event.startTime << ": ";
    if (showCores && event.coreId.has_value()) {
        std::cout << "Core " << *event.coreId << " -> ";
    }
    std::cout << "T";
    if (event.taskId.has_value()) {
        std::cout << *event.taskId;
    } else {
        std::cout << "-";
    }
    std::cout << " " << eventName(event.type);
    if (event.targetCoreId.has_value()) {
        std::cout << " -> Core " << *event.targetCoreId;
    }
    const char* state = stateName(event.state);
    if (state[0] != '\0') {
        std::cout << " [" << state << "]";
    }
    std::cout << "\n";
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
        printTraceEvent(event, false);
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

// Parses a non-negative decimal integer that must consume the entire string.
// Returns false for empty, non-numeric, negative, or overflowing input.
static bool parseCoreCount(const char* text, std::size_t& out) {
    if (text == nullptr || *text == '\0') {
        return false;
    }
    std::size_t value = 0;
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        const std::size_t digit = static_cast<std::size_t>(*p - '0');
        if (value > (std::numeric_limits<std::size_t>::max() - digit) / 10) {
            return false;
        }
        value = value * 10 + digit;
    }
    out = value;
    return true;
}

static void runMultiCore(
    const ahs::Workload& workload,
    std::size_t coreCount,
    const std::string& schedulerName) {

    std::cout << "\n==================================================\n";
    std::cout << "MULTI-CORE EXECUTION\n";
    std::cout << "==================================================\n";
    std::cout << "CPU Cores: " << coreCount << "\n";

    std::unique_ptr<ahs::Scheduler> scheduler;

    if (schedulerName == "adaptive") {
        const ahs::WorkloadClassifier classifier;
        const ahs::WorkloadClassification classification =
            classifier.classify(workload);

        const ahs::SchedulabilityAnalyzer schedulability;
        const ahs::AnalysisResult edfResult =
            schedulability.analyze(workload, ahs::RealtimePolicy::EDF);
        const ahs::AnalysisResult rmResult =
            schedulability.analyze(workload, ahs::RealtimePolicy::RATE_MONOTONIC);

        const ahs::AdaptiveScheduler adaptive;
        const ahs::SchedulingRecommendation recommendation =
            adaptive.recommend(classification, edfResult, rmResult);

        std::cout << "Scheduler: " << recommendation.schedulerName()
                  << " (adaptive)\n";
        std::cout << "Reason: " << recommendation.reason << "\n";
        std::cout << "Note: the adaptive recommendation is based on "
                     "single-CPU schedulability analysis; it is not a "
                     "multi-core schedulability guarantee.\n";

        scheduler = ahs::makeScheduler(recommendation.scheduler);
        if (!scheduler) {
            std::cout << "No execution: no tasks to schedule.\n";
            return;
        }
    } else if (schedulerName == "phase13") {
        // Phase 13 multi-core adaptive: create HybridScheduler with multi-core mode
        scheduler = ahs::makeHybridScheduler(workload, coreCount);
        if (!scheduler) {
            std::cout << "No execution: no tasks to schedule.\n";
            return;
        }
        std::cout << "Scheduler: Hybrid-MC (" << coreCount << " cores)\n";
    } else if (schedulerName == "phase14") {
        // Phase 14 per-core scheduling queue
        scheduler = ahs::makeHybridScheduler(workload, coreCount);
        if (!scheduler) {
            std::cout << "No execution: no tasks to schedule.\n";
            return;
        }
        std::cout << "Scheduler: Per-Core Queue (" << coreCount << " cores)\n";
    } else if (schedulerName == "adaptive") {
        const ahs::WorkloadClassifier classifier;
        const ahs::WorkloadClassification classification =
            classifier.classify(workload);

        const ahs::SchedulabilityAnalyzer schedulability;
        const ahs::AnalysisResult edfResult =
            schedulability.analyze(workload, ahs::RealtimePolicy::EDF);
        const ahs::AnalysisResult rmResult =
            schedulability.analyze(workload, ahs::RealtimePolicy::RATE_MONOTONIC);

        const ahs::AdaptiveScheduler adaptive;
        const ahs::SchedulingRecommendation recommendation =
            adaptive.recommend(classification, edfResult, rmResult);

        std::cout << "Scheduler: " << recommendation.schedulerName()
                  << " (adaptive)\n";
        std::cout << "Reason: " << recommendation.reason << "\n";
        std::cout << "Note: the adaptive recommendation is based on "
                 "single-CPU schedulability analysis; it is not a "
                 "multi-core schedulability guarantee.\n";

        scheduler = ahs::makeScheduler(recommendation.scheduler);
        if (!scheduler) {
            std::cout << "No execution: no tasks to schedule.\n";
            return;
        }
    } else {
        scheduler = createScheduler(schedulerName);
        std::cout << "Scheduler: " << scheduler->name() << "\n";
    }

    std::cout << "\n";

    ahs::ExecutionEngine engine(workload, std::move(scheduler), coreCount);
    const ahs::ExecutionResult result = engine.run();

    for (const auto& event : result.trace()) {
        printTraceEvent(event, coreCount > 1);
    }

    std::cout << "\n==================================================\n";
    std::cout << "FINAL SUMMARY\n";
    std::cout << "==================================================\n";
    std::cout << "Total simulated time: " << result.totalTime() << "\n";
    std::cout << "Total busy time (all cores): " << result.cpuBusyTime()
              << "\n";
    std::cout << "Total idle time (all cores): " << result.cpuIdleTime()
              << "\n";

    std::cout << "\nPer-core utilization = busy time / total simulation time:\n";
    for (const auto& metrics : result.perCoreMetrics()) {
        std::cout << "Core " << metrics.coreId << ":\n";
        std::cout << "  Busy: " << metrics.busyTime << "\n";
        std::cout << "  Idle: " << metrics.idleTime << "\n";
        std::cout << "  Utilization: " << metrics.utilization << "\n";
    }

    std::cout << "\nOverall capacity utilization "
                 "(total busy / (time * cores)): "
              << result.overallCapacityUtilization() << "\n\n";

    std::cout << "Task completion results:\n";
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

    std::cout << "\nDeadline results (multi-core simulation):\n";
    const ahs::DeadlineAnalyzer deadlineAnalyzer;
    const ahs::OverallDeadlineResult deadlines =
        deadlineAnalyzer.analyze(workload, result);
    for (const auto& taskResult : deadlines.taskResults) {
        std::cout << "T" << taskResult.taskId << ": completion=";
        if (taskResult.completionTime.has_value()) {
            std::cout << *taskResult.completionTime;
        } else {
            std::cout << "not completed";
        }
        if (const ahs::Task* task = findTask(workload, taskResult.taskId)) {
            std::cout << ", relative deadline=" << task->getDeadline()
                      << ", absolute deadline=" << taskResult.deadline
                      << " (relative + arrival " << task->getArrivalTime()
                      << ")";
        } else {
            std::cout << ", deadline=" << taskResult.deadline;
        }
        std::cout << ", "
                  << (taskResult.metDeadline ? "MET" : "MISSED") << "\n";
    }
    std::cout << "All deadlines met: "
              << (deadlines.allDeadlinesMet ? "YES" : "NO") << "\n";
    std::cout << "Missed deadlines:  " << deadlines.missedCount << "\n";

    std::cout << "\nNote: the EDF/RM formal schedulability tests model a single "
                 "CPU. They are not applied to multi-core execution; the "
                 "results above are multi-core simulation results.\n";
}

// Phase 17 feasibility verdict text, identical to the human CLI wording.
static const char* feasibilityVerdict(
    const ahs::AnalysisResult& analysis,
    const ahs::OverallDeadlineResult& deadlines) {
    if (analysis.status == ahs::SchedulabilityStatus::SCHEDULABLE) {
        return deadlines.allDeadlinesMet ? "VERIFIED" : "DISCREPANCY";
    }
    if (analysis.status == ahs::SchedulabilityStatus::NOT_SCHEDULABLE) {
        return deadlines.allDeadlinesMet ? "CONSISTENT" : "VERIFIED";
    }
    if (analysis.status == ahs::SchedulabilityStatus::NOT_PROVEN) {
        return "CONSISTENT";
    }
    return "NOT_APPLICABLE";
}

// Feasibility text for the adaptive layer's NONE recommendation.
static void markHybridSkipped(ahs::experiment::JsonExperimentData& data) {
    data.executionSkipped = true;
    data.executionSkipReason = "hybrid decision invalid";
}

// Phase 18: runs the mode's REAL engine configuration and writes one JSON
static std::string resolveWorkloadPath(const std::string& path);

// Phase 18 --json driver: emits one fully self-describing JSON
// experiment document per run to stdout (NDJSON for the "all" mode).
// Everything here re-executes the existing engine with the same
// configuration as the text modes; the JSON layer never computes decisions.
static int runJsonDispatch(const ahs::Workload& defaultWorkload,
                           int argc,
                           char* argv[],
                           const std::string& defaultSource) {
    // Locate the mode token (the first non-"--json" argument) and resolve
    // positional arguments relative to it, so the flag may appear anywhere.
    int modeIndex = -1;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) != "--json") {
            modeIndex = i;
            break;
        }
    }
    const std::string mode =
        (modeIndex >= 0) ? argv[modeIndex] : "lowestid";
    const auto argAt = [argc, argv, modeIndex](int offset) -> const char* {
        if (modeIndex < 0) {
            return nullptr;
        }
        const int index = modeIndex + offset;
        if (index >= argc || std::string(argv[index]) == "--json") {
            return nullptr;
        }
        return argv[index];
    };
    // Core-count validation mirrors the text CLI exactly: phase15/16/17 and
    // multicore REQUIRE a core count; phase13/14 default to 1 when absent.
    const bool coresRequired =
        (mode == "phase15" || mode == "phase16" || mode == "phase17" ||
         mode == "multicore");
    // Positional argument layout depends on the mode: core-requiring modes
    // bind <cores> [workloadFile]; multicore binds <cores> <scheduler>;
    // phase13/14 bind an optional <cores>; every other execution mode binds
    // an optional [workloadFile].
    const char* coreText = nullptr;
    const char* fileText = nullptr;
    if (coresRequired) {
        coreText = argAt(1);
        if (mode == "multicore") {
            // multicore <cores> [scheduler] [workloadFile]
            const char* schedCandidate = argAt(2);
            const char* fileCandidate = argAt(3);
            if (schedCandidate != nullptr && fileCandidate != nullptr) {
                // scheduler + file
                fileText = fileCandidate;
            } else if (schedCandidate != nullptr && fileCandidate == nullptr) {
                // Could be either scheduler or file; check if schedCandidate is a known scheduler
                std::string cand(schedCandidate);
                bool isScheduler = (cand=="lowestid"||cand=="fcfs"||cand=="sjf"||cand=="priority"||cand=="rr"||cand=="rr4"||cand=="edf"||cand=="rm"||cand=="adaptive"||cand=="hybrid"||cand=="phase13"||cand=="phase14"||cand=="phase15"||cand=="phase16"||cand=="phase17"||cand=="gedf"||cand=="g-edf"||cand=="global-edf");
                if (!isScheduler) {
                    fileText = schedCandidate;
                }
            }
        } else {
            fileText = argAt(2);
        }
    } else if (mode == "phase13" || mode == "phase14") {
        coreText = argAt(1);
    } else {
        fileText = argAt(1);
    }
    std::size_t coreCount = 1;
    if (coresRequired && coreText == nullptr) {
        std::cerr << mode << " requires a core count\n\n";
        printUsage(argv[0], std::cerr);
        return 1;
    }
    if (coreText != nullptr) {
        std::size_t parsed = 0;
        if (!parseCoreCount(coreText, parsed)) {
            std::cerr << "invalid core count: " << coreText << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        if (parsed < 1 || parsed > ahs::kMaxSimulatedCores) {
            std::cerr << "core count must be between 1 and "
                      << ahs::kMaxSimulatedCores << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        coreCount = parsed;
    }

    // Every execution mode accepts an optional workload file (the argument
    // right after the mode / core count) that replaces the default workload
    // exactly like the text modes. "all" and "multicore" have fixed
    // positional layouts and keep their defaults.
    const bool fileAcceptingMode =
        (mode == "lowestid" || mode == "fcfs" || mode == "sjf" ||
         mode == "priority" || mode == "rr" || mode == "rr4" ||
         mode == "edf" || mode == "rm" || mode == "adaptive" ||
         mode == "hybrid" || mode == "phase15" || mode == "phase16" ||
         mode == "phase17" || mode == "multicore");
    ahs::Workload workload = defaultWorkload;
    std::string workloadSource = defaultSource;
    if (fileAcceptingMode && fileText != nullptr) {
        ahs::WorkloadParser fileParser(resolveWorkloadPath(fileText));
        workload = fileParser.parse();
        if (!fileParser.succeeded()) {
            const auto error = fileParser.error();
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
        workloadSource = fileText;
    }

    const ahs::SchedulabilityAnalyzer schedulability;
    const ahs::AnalysisResult edfResult =
        schedulability.analyze(workload, ahs::RealtimePolicy::EDF);
    const ahs::AnalysisResult rmResult =
        schedulability.analyze(workload, ahs::RealtimePolicy::RATE_MONOTONIC);

    ahs::experiment::JsonExperimentData data;
    data.run.coreCount = coreCount;
    data.workloadSource = workloadSource;
    data.edfAnalysis = edfResult;
    data.rmAnalysis = rmResult;

    if (mode == "all") {
        const char* schedulers[] = {
            "lowestid", "fcfs", "sjf", "priority", "rr", "rr4", "edf", "rm"
        };
        for (const char* name : schedulers) {
            ahs::experiment::JsonExperimentData allData = data;
            allData.run.mode = name;
            allData.run.scheduler = name;
            std::unique_ptr<ahs::Scheduler> scheduler = createScheduler(name);
            allData.run.quantum = scheduler ? scheduler->getQuantum() : 0;
            ahs::ExecutionEngine engine(workload, std::move(scheduler));
            const ahs::ExecutionResult result = engine.run();
            ahs::experiment::writeExperimentJson(std::cout, workload, result,
                                                 allData);
        }
        return 0;
    }

    if (mode == "lowestid" || mode == "fcfs" || mode == "sjf" ||
        mode == "priority" || mode == "rr" || mode == "rr4" || mode == "edf" ||
        mode == "rm") {
        data.run.mode = mode;
        data.run.scheduler = mode;
        std::unique_ptr<ahs::Scheduler> scheduler = createScheduler(mode);
        data.run.quantum = scheduler ? scheduler->getQuantum() : 0;
        ahs::ExecutionEngine engine(workload, std::move(scheduler));
        const ahs::ExecutionResult result = engine.run();
        ahs::experiment::writeExperimentJson(std::cout, workload, result,
                                             data);
        return 0;
    }

    if (mode == "adaptive") {
        data.run.mode = "adaptive";
        const ahs::WorkloadClassifier classifier;
        data.classification = classifier.classify(workload);
        if (!data.classification->valid) {
            data.classification.reset();
            data.executionSkipped = true;
            data.executionSkipReason = "workload classification failed";
            ahs::experiment::writeExperimentJson(
                std::cout, workload, ahs::ExecutionResult{}, data);
            return 0;
        }
        const ahs::AdaptiveScheduler adaptive;
        data.recommendation =
            adaptive.recommend(*data.classification, edfResult, rmResult);
        if (data.recommendation->scheduler ==
            ahs::RecommendedScheduler::NONE) {
            data.executionSkipped = true;
            data.executionSkipReason = "no tasks to schedule";
            ahs::experiment::writeExperimentJson(
                std::cout, workload, ahs::ExecutionResult{}, data);
            return 0;
        }
        data.run.scheduler = data.recommendation->schedulerKey();
        std::unique_ptr<ahs::Scheduler> scheduler =
            ahs::makeScheduler(data.recommendation->scheduler);
        data.run.quantum = scheduler ? scheduler->getQuantum() : 0;
        ahs::ExecutionEngine engine(workload, std::move(scheduler));
        const ahs::ExecutionResult result = engine.run();
        ahs::experiment::writeExperimentJson(std::cout, workload, result,
                                             data);
        return 0;
    }

    // hybrid / phase13 / phase14 / phase15 / multicore-hybrid use the real
    // HybridScheduler decision and execution.
    if (mode == "hybrid" || mode == "phase13" || mode == "phase14" ||
        mode == "phase15" || mode == "multicore-hybrid") {
        data.run.mode = mode;
        data.run.scheduler = "hybrid";
        ahs::HybridScheduler scheduler(workload, coreCount);
        if (!scheduler.isValid()) {
            data.hybridError = scheduler.getDecision().reason;
            markHybridSkipped(data);
            ahs::experiment::writeExperimentJson(
                std::cout, workload, ahs::ExecutionResult{}, data);
            return 0;
        }
        data.hybridValid = true;
        data.profile = scheduler.getProfile();
        data.decision = scheduler.getDecision();
        if (data.decision->selectedPolicy == ahs::HybridPolicy::NONE) {
            data.executionSkipped = true;
            data.executionSkipReason = "hybrid selected no execution policy";
            ahs::experiment::writeExperimentJson(
                std::cout, workload, ahs::ExecutionResult{}, data);
            return 0;
        }
        ahs::ExecutionEngine engine(
            workload, std::make_unique<ahs::HybridScheduler>(workload, coreCount),
            coreCount,
            /* enableAdaptiveBalancing = */ mode == "phase15");
        const ahs::ExecutionResult result = engine.run();
        ahs::experiment::writeExperimentJson(std::cout, workload, result,
                                             data);
        return 0;
    }

    if (mode == "phase16" || mode == "phase17") {
        data.run.mode = mode;
        data.run.scheduler = "gedf";
        if (mode == "phase17") {
            const ahs::GlobalSchedulabilityAnalyzer globalAnalyzer;
            const ahs::AnalysisResult gedfResult =
                globalAnalyzer.analyze(workload, coreCount);
            data.gedfAnalysis = gedfResult;
            const ahs::UtilizationAnalyzer utilizationAnalyzer(
                static_cast<double>(coreCount));
            const ahs::UtilizationResult utilization =
                utilizationAnalyzer.analyze(workload);
            if (utilization.valid) {
                double maxUtilization = 0.0;
                for (const auto& entry : utilization.perTask) {
                    maxUtilization =
                        std::max(maxUtilization, entry.utilization);
                }
                data.gedfMaxUtilization = maxUtilization;
            }
        }
        ahs::ExecutionEngine engine(
            workload, std::make_unique<ahs::EDFScheduler>(), coreCount,
            /* enableAdaptiveBalancing = */ false,
            /* imbalanceThreshold = */ 0.25,
            /* enableGlobalScheduling = */ true);
        const ahs::ExecutionResult result = engine.run();
        if (mode == "phase17") {
            const ahs::DeadlineAnalyzer deadlineAnalyzer;
            const ahs::OverallDeadlineResult deadlines =
                deadlineAnalyzer.analyze(workload, result);
            if (data.gedfAnalysis.has_value()) {
                data.feasibilityResult =
                    feasibilityVerdict(*data.gedfAnalysis, deadlines);
            }
        }
        ahs::experiment::writeExperimentJson(std::cout, workload, result,
                                             data);
        return 0;
    }

    if (mode == "multicore") {
        data.run.mode = "multicore";
        std::string multicoreScheduler = "lowestid";
        const char* schedulerText = argAt(2);
        if (schedulerText != nullptr) {
            multicoreScheduler = schedulerText;
        }
        if (multicoreScheduler == "hybrid") {
            data.run.mode = "multicore-hybrid";
            data.run.scheduler = "hybrid";
            ahs::HybridScheduler scheduler(workload, coreCount);
            if (!scheduler.isValid()) {
                data.hybridError = scheduler.getDecision().reason;
                markHybridSkipped(data);
                ahs::experiment::writeExperimentJson(
                    std::cout, workload, ahs::ExecutionResult{}, data);
                return 0;
            }
            data.hybridValid = true;
            data.profile = scheduler.getProfile();
            data.decision = scheduler.getDecision();
            if (data.decision->selectedPolicy == ahs::HybridPolicy::NONE) {
                data.executionSkipped = true;
                data.executionSkipReason =
                    "hybrid selected no execution policy";
                ahs::experiment::writeExperimentJson(
                    std::cout, workload, ahs::ExecutionResult{}, data);
                return 0;
            }
            ahs::ExecutionEngine engine(
                workload,
                std::make_unique<ahs::HybridScheduler>(workload, coreCount),
                coreCount);
            const ahs::ExecutionResult result = engine.run();
            ahs::experiment::writeExperimentJson(std::cout, workload, result,
                                                 data);
            return 0;
        }
        if (multicoreScheduler != "adaptive" &&
            createScheduler(multicoreScheduler) == nullptr) {
            std::cerr << "Unknown scheduler: " << multicoreScheduler << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        std::unique_ptr<ahs::Scheduler> scheduler;
        if (multicoreScheduler == "adaptive") {
            const ahs::WorkloadClassifier classifier;
            data.classification = classifier.classify(workload);
            if (!data.classification->valid) {
                data.classification.reset();
                data.executionSkipped = true;
                data.executionSkipReason = "workload classification failed";
                ahs::experiment::writeExperimentJson(
                    std::cout, workload, ahs::ExecutionResult{}, data);
                return 0;
            }
            const ahs::AdaptiveScheduler adaptive;
            data.recommendation = adaptive.recommend(
                *data.classification, edfResult, rmResult);
            if (data.recommendation->scheduler ==
                ahs::RecommendedScheduler::NONE) {
                data.executionSkipped = true;
                data.executionSkipReason = "no tasks to schedule";
                ahs::experiment::writeExperimentJson(
                    std::cout, workload, ahs::ExecutionResult{}, data);
                return 0;
            }
            data.run.scheduler = data.recommendation->schedulerKey();
            scheduler =
                ahs::makeScheduler(data.recommendation->scheduler);
        } else {
            data.run.scheduler = multicoreScheduler;
            scheduler = createScheduler(multicoreScheduler);
        }
        data.run.quantum = scheduler ? scheduler->getQuantum() : 0;
        ahs::ExecutionEngine engine(workload, std::move(scheduler), coreCount);
        const ahs::ExecutionResult result = engine.run();
        ahs::experiment::writeExperimentJson(std::cout, workload, result,
                                             data);
        return 0;
    }

    // Unknown mode: mirror the text CLI behavior without touching the JSON
    // contract (an unknown mode is a usage error reported on stderr).
    std::cerr << "Unknown scheduler: " << mode << "\n";
    return 1;
}

// Resolve a possibly-relative workload path against the executable's
// directory when it does not exist relative to the current directory, so
// the binary behaves identically regardless of the caller's cwd.
static std::string resolveWorkloadPath(const std::string& path) {
    {
        std::ifstream probe(path);
        if (probe.good()) {
            return path;
        }
    }
    if (path.empty() || path[0] == '/' || path[0] == '\\' ||
        (path.size() >= 3 && path[1] == ':')) {
        return path;  // absolute or drive-qualified: let the parser report it
    }
#ifdef _WIN32
    char modulePath[MAX_PATH];
    const DWORD length = GetModuleFileNameA(NULL, modulePath, MAX_PATH);
    if (length > 0) {
        std::string directory(modulePath, length);
        const std::size_t slash = directory.find_last_of("\\/");
        if (slash != std::string::npos) {
            directory = directory.substr(0, slash);
        }
        const std::string candidate = directory + "\\" + path;
        std::ifstream probe(candidate);
        if (probe.good()) {
            return candidate;
        }
    }
#endif
#ifdef AHS_RTOS_SOURCE_DIR
    {
        const std::string candidate =
            std::string(AHS_RTOS_SOURCE_DIR) + "/" + path;
        std::ifstream probe(candidate);
        if (probe.good()) {
            return candidate;
        }
    }
#endif
    return path;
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

    ahs::WorkloadParser parser(resolveWorkloadPath(
        "examples/workloads/basic_workload.txt"));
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

    // Phase 18: --json anywhere on the command line switches to the
    // deterministic machine-readable experiment protocol (exactly one JSON
    // document per run on stdout, NDJSON for the "all" mode).
    bool jsonMode = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--json") {
            jsonMode = true;
            break;
        }
    }
    if (jsonMode) {
        return runJsonDispatch(workload, argc, argv,
                               "examples/workloads/basic_workload.txt");
    }

    std::cout << "==================================================\n";
    std::cout << "AHS-RTOS WORKLOAD\n";
    std::cout << "==================================================\n";
    std::cout << "Tasks: " << workload.taskCount() << "\n\n";

    for (const auto& task : workload) {
        std::cout
            << "Task "
            << task.getId()
            << "\n";

        std::cout
            << "Arrival: "
            << task.getArrivalTime()
            << "\n";

        std::cout
            << "Priority: "
            << task.getPriority()
            << "\n";

        std::cout
            << "Deadline: "
            << task.getDeadline()
            << "\n";

        std::cout
            << "Period: "
            << task.getPeriod()
            << "\n";

        std::cout
            << "WCET: "
            << task.getWcet()
            << "\n";

        std::cout
            << "Phases: ";

        const auto& phases = task.getPhases();

        for (std::size_t i = 0;
             i < phases.size();
             ++i) {
            const auto& phase = phases[i];

            std::cout
                << (phase.type == ahs::PhaseType::CPU
                        ? "CPU"
                        : "IO")
                << "("
                << phase.duration
                << ")";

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

    // ------------------------------------------------------------
    // SCHEDULER DISPATCH
    // ------------------------------------------------------------

    if (schedulerName == "all") {
        const char* schedulers[] = {
            "lowestid", "fcfs", "sjf", "priority", "rr", "rr4", "edf", "rm"
        };
        for (const char* name : schedulers) {
            runWithScheduler(workload, createScheduler(name));
        }
    } else if (schedulerName == "adaptive") {
        runAdaptive(workload);
    } else if (schedulerName == "hybrid") {
        runWithHybrid(workload, 1);
    } else if (schedulerName == "phase13") {
        // Phase 13: multi-core adaptive scheduling
        // Usage: AHS-RTOS phase13 [coreCount]
        std::size_t coreCount = 1;
        if (argc >= 3) {
            if (!parseCoreCount(argv[2], coreCount)) {
                std::cerr << "invalid core count: " << argv[2] << "\n\n";
                printUsage(argv[0], std::cerr);
                return 1;
            }
            if (coreCount < 1 || coreCount > ahs::kMaxSimulatedCores) {
                std::cerr << "core count must be between 1 and "
                          << ahs::kMaxSimulatedCores << "\n\n";
                printUsage(argv[0], std::cerr);
                return 1;
            }
        }
        runWithPhase13(workload, coreCount);
    } else if (schedulerName == "phase14") {
        // Phase 14 per-core scheduling queue
        // Usage: AHS-RTOS phase14 [coreCount]
        std::size_t coreCount = 1;
        if (argc >= 3) {
            if (!parseCoreCount(argv[2], coreCount)) {
                std::cerr << "invalid core count: " << argv[2] << "\n\n";
                printUsage(argv[0], std::cerr);
                return 1;
            }
            if (coreCount < 1 || coreCount > ahs::kMaxSimulatedCores) {
                std::cerr << "core count must be between 1 and "
                          << ahs::kMaxSimulatedCores << "\n\n";
                return 1;
            }
        }
        runWithPhase14(workload, coreCount);
    } else if (schedulerName == "phase15") {
        // Phase 15 adaptive load balancing + work stealing
        // Usage: AHS-RTOS phase15 <cores> [workloadFile]
        if (argc < 3) {
            std::cerr << "phase15 requires a core count\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        std::size_t coreCount = 0;
        if (!parseCoreCount(argv[2], coreCount)) {
            std::cerr << "invalid core count: " << argv[2] << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        if (coreCount < 1 || coreCount > ahs::kMaxSimulatedCores) {
            std::cerr << "core count must be between 1 and "
                      << ahs::kMaxSimulatedCores << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }

        ahs::Workload phase15Workload = workload;
        if (argc >= 4) {
            ahs::WorkloadParser phase15Parser(resolveWorkloadPath(argv[3]));
            phase15Workload = phase15Parser.parse();
            if (!phase15Parser.succeeded()) {
                const auto error = phase15Parser.error();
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
        }
        runWithPhase15(phase15Workload, coreCount);
    } else if (schedulerName == "phase16") {
        // Phase 16 global G-EDF multiprocessor scheduling
        // Usage: AHS-RTOS phase16 <cores> [workloadFile]
        if (argc < 3) {
            std::cerr << "phase16 requires a core count\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        std::size_t coreCount = 0;
        if (!parseCoreCount(argv[2], coreCount)) {
            std::cerr << "invalid core count: " << argv[2] << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        if (coreCount < 1 || coreCount > ahs::kMaxSimulatedCores) {
            std::cerr << "core count must be between 1 and "
                      << ahs::kMaxSimulatedCores << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }

        ahs::Workload phase16Workload = workload;
        if (argc >= 4) {
            ahs::WorkloadParser phase16Parser(resolveWorkloadPath(argv[3]));
            phase16Workload = phase16Parser.parse();
            if (!phase16Parser.succeeded()) {
                const auto error = phase16Parser.error();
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
        }
        runWithPhase16(phase16Workload, coreCount);
    } else if (schedulerName == "phase17") {
        // Phase 17 global G-EDF schedulability analysis + feasibility verification
        // Usage: AHS-RTOS phase17 <cores> [workloadFile]
        if (argc < 3) {
            std::cerr << "phase17 requires a core count\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        std::size_t coreCount = 0;
        if (!parseCoreCount(argv[2], coreCount)) {
            std::cerr << "invalid core count: " << argv[2] << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        if (coreCount < 1 || coreCount > ahs::kMaxSimulatedCores) {
            std::cerr << "core count must be between 1 and "
                      << ahs::kMaxSimulatedCores << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }

        ahs::Workload phase17Workload = workload;
        if (argc >= 4) {
            ahs::WorkloadParser phase17Parser(resolveWorkloadPath(argv[3]));
            phase17Workload = phase17Parser.parse();
            if (!phase17Parser.succeeded()) {
                const auto error = phase17Parser.error();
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
        }
        runWithPhase17(phase17Workload, coreCount);
    } else if (schedulerName == "multicore") {
        if (argc < 3) {
            std::cerr << "multicore requires a core count\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }

        std::size_t coreCount = 0;
        if (!parseCoreCount(argv[2], coreCount)) {
            std::cerr << "invalid core count: " << argv[2] << "\n";
            std::cerr << "core count must be a positive integer\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        if (coreCount < 1 || coreCount > ahs::kMaxSimulatedCores) {
            std::cerr << "core count must be between 1 and "
                      << ahs::kMaxSimulatedCores << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }

        std::string multicoreScheduler = "lowestid";
        if (argc >= 4) {
            multicoreScheduler = argv[3];
        }
        if (multicoreScheduler != "adaptive" && multicoreScheduler != "hybrid" &&
            createScheduler(multicoreScheduler) == nullptr) {
            std::cerr << "Unknown scheduler: " << multicoreScheduler << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }

        if (multicoreScheduler == "hybrid") {
            runWithHybrid(workload, coreCount);
        } else {
            runMultiCore(workload, coreCount, multicoreScheduler);
        }
    } else {
        auto scheduler = createScheduler(schedulerName);
        if (!scheduler) {
            std::cerr << "Unknown scheduler: " << schedulerName << "\n\n";
            printUsage(argv[0], std::cerr);
            return 1;
        }
        // Warn if an unexpected extra argument was passed -- basic schedulers do not
        // accept a workload-file positional argument (only phase15/16/17 do).
        if (argc >= 3 && std::string(argv[2]) != "--json") {
            std::cerr << "Warning: unexpected argument '" << argv[2] << "' ignored.\n";
            std::cerr << "Basic schedulers use the default workload. "
                         "To specify a workload file use phase15/16/17.\n";
        }
        runWithScheduler(workload, std::move(scheduler));
    }

    ahs::System sys;
    sys.start();
    return 0;
}
