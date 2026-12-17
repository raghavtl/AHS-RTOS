#include "HybridSchedulerTypes.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <sstream>

#include "../adaptive/AdaptiveScheduler.h"
#include "../adaptive/SchedulingRecommendation.h"
#include "../classification/WorkloadClassifier.h"
#include "../realtime/DeadlineAnalyzer.h"
#include "../realtime/EDFAnalyzer.h"
#include "../realtime/RMAnalyzer.h"
#include "../realtime/SchedulabilityAnalyzer.h"
#include "../realtime/UtilizationAnalyzer.h"
#include "../scheduler/EDFScheduler.h"
#include "../scheduler/FCFSScheduler.h"
#include "../scheduler/PriorityScheduler.h"
#include "../scheduler/RMScheduler.h"
#include "../scheduler/RoundRobinScheduler.h"
#include "../scheduler/SJFScheduler.h"
#include "../scheduler/HybridScheduler.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <memory>
#include <sstream>
#include "../scheduler/HybridScheduler.h"

namespace ahs {
// ----------------------------------------------------------------------------
// WorkloadProfile construction
// ----------------------------------------------------------------------------

WorkloadProfile buildWorkloadProfile(
    const WorkloadClassification& classification,
    const AnalysisResult& edfAnalysis,
    const AnalysisResult& rmAnalysis,
    const Workload& workload,
    std::size_t coreCount) {

    WorkloadProfile profile;
    profile.taskCount = classification.taskCount;
    profile.totalCpuExecution = classification.totalCpuExecution;
    profile.totalIoExecution = classification.totalIoExecution;
    profile.cpuIoRatio = classification.cpuIoRatio;
    profile.computeMix = classification.computeMix;
    profile.realTimePresent = classification.realTimePresent;
    profile.periodicPresent = classification.periodicPresent;
    profile.allPeriodicRealTime = classification.allPeriodicRealTime;
    profile.totalUtilization = classification.totalUtilization;
    profile.hasUtilization = classification.hasUtilization;
    profile.hasExplicitPriorities = classification.hasExplicitPriorities;
    profile.prioritiesDistinct = classification.prioritiesDistinct;
    profile.coreCount = coreCount;

    // Phase 13: initialize per-core distribution vectors for multi-core mode
    if (coreCount > 1) {
        profile.perCoreTaskCount.assign(coreCount, 0);
        profile.perCoreCpuExecution.assign(coreCount, 0);
        profile.perCoreIoExecution.assign(coreCount, 0);
        profile.perCorePolicy.assign(coreCount, HybridPolicy::FCFS);
    }

    // Deadline pressure: compute min/max absolute deadline and average pressure
    long long minAbsDl = std::numeric_limits<long long>::max();
    long long maxAbsDl = 0;
    double totalPressure = 0.0;
    std::size_t pressureCount = 0;

    long long earliestArr = std::numeric_limits<long long>::max();
    long long latestArr = 0;

    for (const auto& task : workload) {
        long long absDl = absoluteDeadline(task);
        long long arr = task.getArrivalTime();

        if (task.getDeadline() > 0) {
            minAbsDl = std::min(minAbsDl, absDl);
            maxAbsDl = std::max(maxAbsDl, absDl);
        }
        earliestArr = std::min(earliestArr, arr);
        latestArr = std::max(latestArr, arr);

        long long exec = cpuExecutionRequirement(task);
        if (task.getDeadline() > 0 && exec > 0) {
            totalPressure += static_cast<double>(exec) / static_cast<double>(task.getDeadline());
            ++pressureCount;
        }
    }

    if (minAbsDl == std::numeric_limits<long long>::max()) {
        minAbsDl = 0;
    }
    profile.minAbsoluteDeadline = minAbsDl;
    profile.maxAbsoluteDeadline = maxAbsDl;
    profile.avgDeadlinePressure = (pressureCount > 0) ? totalPressure / pressureCount : 0.0;
    profile.earliestArrival = earliestArr;
    profile.latestArrival = latestArr;
    profile.simultaneousArrivals = (earliestArr == latestArr && workload.taskCount() > 1);

    // Schedulability results
    profile.edfSchedulable = edfAnalysis.schedulable();
    profile.rmSchedulable = rmAnalysis.schedulable();
    profile.edfProven = (edfAnalysis.status == SchedulabilityStatus::SCHEDULABLE);
    profile.rmProven = (rmAnalysis.status == SchedulabilityStatus::SCHEDULABLE);

    // Phase 13: distribute task characteristics across cores
    // when multi-core mode is requested (coreCount > 1).
    if (coreCount > 1 && profile.taskCount > 0) {
        // Build per-task characterization for distribution
        struct TaskCharacteristics {
            std::size_t taskIdx;        // index in the workload
            long long cpuExecution;
            long long ioExecution;
            int deadline;
            bool hasPeriod;
            double utilization; // if periodic
            int priority;
        };

        std::vector<TaskCharacteristics> taskChars;
        taskChars.reserve(workload.taskCount());

        // We need a way to iterate tasks by index; Workload has operator[]
        for (std::size_t i = 0; i < workload.taskCount(); ++i) {
            const auto& task = workload[i];
            TaskCharacteristics tc;
            tc.taskIdx = i;
            tc.cpuExecution = cpuExecutionRequirement(task);
            tc.ioExecution = ioExecutionRequirement(task);
            tc.deadline = task.getDeadline();
            tc.hasPeriod = task.getPeriod() > 0;
            if (tc.hasPeriod) {
                tc.utilization = taskUtilization(task);
            } else {
                tc.utilization = 0.0;
            }
            tc.priority = task.getPriority();
            taskChars.push_back(std::move(tc));
        }

        // Sort tasks by characteristic group for round-robin distribution:
        // primary: has period (periodic RT) first (group periodic together)
        // secondary: higher utilization first
        // tertiary: higher deadline pressure
        std::sort(taskChars.begin(), taskChars.end(),
            [](const TaskCharacteristics& a, const TaskCharacteristics& b) {
                bool aHasPeriod = a.hasPeriod;
                bool bHasPeriod = b.hasPeriod;
                if (aHasPeriod != bHasPeriod) return aHasPeriod > bHasPeriod;
                if (a.utilization != b.utilization) return a.utilization > b.utilization;
                // tertiary: higher deadline pressure (execution / deadline)
                double aPressure = a.deadline > 0 ? a.cpuExecution / static_cast<double>(a.deadline) : 0;
                double bPressure = b.deadline > 0 ? b.cpuExecution / static_cast<double>(b.deadline) : 0;
                return aPressure > bPressure;
            });

        // Distribute tasks across cores round-robin
        // This groups similar-task types together on the same core
        for (std::size_t i = 0; i < taskChars.size(); ++i) {
            std::size_t core = i % coreCount;
            profile.perCoreTaskCount[core]++;
            profile.perCoreCpuExecution[core] += taskChars[i].cpuExecution;
            profile.perCoreIoExecution[core] += taskChars[i].ioExecution;

            // Assign per-core policy based on the dominant characteristic
            // of this core's task subset
            bool hasPeriodicRT = taskChars[i].hasPeriod;
            bool hasRealTime = taskChars[i].deadline > 0;
            bool hasIO = taskChars[i].ioExecution > 0;
            double util = taskChars[i].utilization;
            int pri = taskChars[i].priority;

            HybridPolicy policy = HybridPolicy::FCFS; // default

            if (hasPeriodicRT && !hasRealTime) {
                // Periodic, no hard deadline -> RM candidate
                policy = HybridPolicy::RATE_MONOTONIC;
            } else if (hasRealTime && !hasPeriodicRT) {
                // Aperiodic real-time -> EDF
                policy = HybridPolicy::EDF;
            } else if (hasIO) {
                // I/O-bound -> SJF
                policy = HybridPolicy::SJF;
            } else if (util > 1.0) {
                // CPU-bound -> FCFS
                policy = HybridPolicy::FCFS;
            } else {
                // Mixed -> Round Robin
                policy = HybridPolicy::ROUND_ROBIN;
            }

            profile.perCorePolicy[core] = policy; // last word, but per-core avg
        }

        // Compute load balance metric: std-dev of per-core utilization
        // First compute per-core utilization
        std::vector<double> coreUtils(coreCount, 0.0);
        for (std::size_t core = 0; core < coreCount; ++core) {
            long long total = profile.perCoreCpuExecution[core] + profile.perCoreIoExecution[core];
            if (total > 0) {
                // Utilization proxy: CPU / (CPU+IO) gives CPU-bound fraction
                coreUtils[core] = static_cast<double>(profile.perCoreCpuExecution[core]) / static_cast<double>(total);
            } else {
                coreUtils[core] = 0.5; // neutral
            }
        }

        // Compute population standard deviation as load imbalance
        double sum = 0.0;
        for (double u : coreUtils) sum += u;
        double avg = sum / static_cast<double>(coreCount);

        double sqDiffSum = 0.0;
        for (double u : coreUtils) {
            sqDiffSum += (u - avg) * (u - avg);
        }
        double stddev = std::sqrt(sqDiffSum / static_cast<double>(coreCount));

        // Normalize to 0.0-1.0 range: a std-dev of 0.5 = moderate imbalance
        // std-dev of 0.0 = perfectly balanced
        // std-dev of 1.0 = extreme imbalance
        profile.loadBalance = std::min(1.0, std::max(0.0, stddev));
    } else {
        // Single-core mode: default values
        profile.perCoreTaskCount = { profile.taskCount };
        profile.perCoreCpuExecution = { profile.totalCpuExecution };
        profile.perCoreIoExecution = { profile.totalIoExecution };
        profile.perCorePolicy = { HybridPolicy::FCFS };
        profile.loadBalance = 0.0; // perfectly balanced with 1 core
    }

    return profile;
}

// ----------------------------------------------------------------------------
// Hybrid decision logic
// ----------------------------------------------------------------------------

namespace {

// Helper: compute a score for each policy based on the profile.
// Returns a vector of (policy, score) pairs, higher is better.
// This replaces a giant if/else chain with a transparent scoring system.
// Phase 13: extended with multi-core-aware scoring.
std::vector<std::pair<HybridPolicy, double>> scorePolicies(const WorkloadProfile& profile) {
    std::vector<std::pair<HybridPolicy, double>> scores;

    // ============================================================
    // REAL-TIME WORKLOADS
    // ============================================================
    if (profile.realTimePresent) {
        // Check for overload condition
        bool overloaded = profile.hasUtilization && profile.totalUtilization > 1.0;

        // EDF score: favors EDF for deadline-sensitive work
        double edfScore = 0.0;
        if (profile.edfProven) {
            edfScore += 100.0;  // Proven schedulable
        } else if (profile.edfSchedulable) {
            edfScore += 50.0;   // Inconclusive but not proven unschedulable
        } else if (overloaded) {
            edfScore += 40.0;   // EDF preferred for overloaded real-time
        }
        // Prefer EDF for high deadline pressure
        edfScore += profile.avgDeadlinePressure * 20.0;
        // Prefer EDF for aperiodic or non-implicit deadline real-time workloads
        if (!profile.allPeriodicRealTime) {
            edfScore += 10.0;
        }
        // Multi-core: EDF is more adaptable across cores
        if (profile.coreCount > 1) {
            edfScore += 8.0;  // increased from 5.0 for multi-core awareness
        }
        scores.emplace_back(HybridPolicy::EDF, edfScore);

        // RM score: prefers RM for proven periodic implicit-deadline workloads
        double rmScore = 0.0;
        if (profile.rmProven) {
            rmScore += 100.0;  // Proven schedulable
        } else if (profile.rmSchedulable) {
            rmScore += 30.0;
        }
        // RM shines with implicit deadlines and periodic tasks (but not when overloaded or non-implicit)
        if (profile.allPeriodicRealTime && !overloaded && profile.rmProven) {
            rmScore += 15.0;
        }
        // Lower overhead for many tasks with fixed priorities
        if (profile.taskCount > 10) {
            rmScore += 5.0;
        }
        // Multi-core: RM scales well with many cores for periodic workloads
        if (profile.coreCount > 1 && profile.allPeriodicRealTime) {
            rmScore += 6.0;
        }
        scores.emplace_back(HybridPolicy::RATE_MONOTONIC, rmScore);

        // Priority scheduler as fallback for real-time with explicit priorities
        if (profile.hasExplicitPriorities && profile.prioritiesDistinct) {
            double priScore = 20.0;
            priScore += profile.taskCount * 2.0;
            // Multi-core: priority works well when each core has distinct priority sets
            if (profile.coreCount >= profile.taskCount) {
                priScore += 5.0; // cores exceed tasks, good fit
            }
            scores.emplace_back(HybridPolicy::PRIORITY, priScore);
        }

        // Round Robin for real-time overload / mixed with I/O
        if (profile.totalIoExecution > 0) {
            double rrScore = 10.0;
            rrScore += (profile.totalIoExecution / static_cast<double>(profile.totalCpuExecution + 1)) * 10.0;
            // Multi-core: RR is good for mixed workloads across cores
            if (profile.coreCount > 1) {
                rrScore += 3.0;
            }
            scores.emplace_back(HybridPolicy::ROUND_ROBIN, rrScore);
        }
    }
    // ============================================================
    // NON-REAL-TIME WORKLOADS
    // ============================================================
    else {
        // Explicit priorities
        if (profile.hasExplicitPriorities && profile.prioritiesDistinct) {
            scores.emplace_back(HybridPolicy::PRIORITY, 100.0);
        }

        // Compute-mix based selection (matching AdaptiveScheduler logic)
        // Use the classification's computeMix directly instead of recalculating from ratio
        switch (profile.computeMix) {
            case ComputeMix::CPU_BOUND:
                scores.emplace_back(HybridPolicy::FCFS, 80.0);
                break;
            case ComputeMix::IO_BOUND:
                scores.emplace_back(HybridPolicy::SJF, 80.0);
                break;
            case ComputeMix::MIXED:
                scores.emplace_back(HybridPolicy::ROUND_ROBIN, 80.0);
                break;
            case ComputeMix::NONE:
            default:
                // NONE means no CPU or I/O work at all; default to FCFS
                scores.emplace_back(HybridPolicy::FCFS, 80.0);
                break;
        }

        // FCFS as general default
        scores.emplace_back(HybridPolicy::FCFS, 50.0);

        // Overload consideration for non-real-time
        if (profile.hasUtilization && profile.totalUtilization > 1.0) {
            // For overload, RR gives fair progress
            for (auto& s : scores) {
                if (s.first == HybridPolicy::ROUND_ROBIN) {
                    s.second += 20.0;
                }
            }
        }
    }

    // ============================================================
    // TIE-BREAKING: deterministic secondary factors
    // ============================================================
    for (auto& s : scores) {
        // Deterministic: smaller policy enum value wins ties
        s.second += (1.0 - static_cast<int>(s.first) * 0.001);
    }

    // Sort by score descending (deterministic stable_sort preserves policy enum order for ties)
    std::stable_sort(scores.begin(), scores.end(),
        [](const auto& a, const auto& b) { return a.second > b.second; });

    return scores;
}

} // anonymous namespace

HybridDecision makeHybridDecision(const WorkloadProfile& profile) {
    HybridDecision decision;

    if (profile.taskCount == 0) {
        decision.selectedPolicy = HybridPolicy::NONE;
        decision.reason = "empty workload: no tasks to schedule";
        return decision;
    }

    auto scores = scorePolicies(profile);

    if (scores.empty()) {
        decision.selectedPolicy = HybridPolicy::FCFS;
        decision.reason = "no policy matched; defaulting to FCFS";
        return decision;
    }

    decision.selectedPolicy = scores[0].first;

    // Build explanation
    std::ostringstream reason;
    reason << "Selected " << hybridPolicyName(decision.selectedPolicy) << " based on: ";

    bool first = true;
    for (const auto& s : scores) {
        if (s.second > 0) {
            if (!first) reason << "; ";
            first = false;
            reason << hybridPolicyName(s.first) << " score=" << s.second;
        }
    }
    decision.reason = reason.str();

    // Decision factors for explainability
    decision.factors.push_back({"task_count", std::to_string(profile.taskCount), "Number of tasks in workload"});
    decision.factors.push_back({"real_time_present", profile.realTimePresent ? "true" : "false", "Any task has a deadline"});
    decision.factors.push_back({"periodic_present", profile.periodicPresent ? "true" : "false", "Any task has a period"});
    decision.factors.push_back({"all_periodic_real_time", profile.allPeriodicRealTime ? "true" : "false", "All tasks are periodic real-time"});
    decision.factors.push_back({"total_utilization", std::to_string(profile.totalUtilization), "Sum of C/T for periodic tasks"});
    decision.factors.push_back({"cpu_io_ratio", profile.cpuIoRatio ? std::to_string(*profile.cpuIoRatio) : "N/A", "CPU vs I/O execution ratio"});
    decision.factors.push_back({"deadline_pressure", std::to_string(profile.avgDeadlinePressure), "Average execution/deadline ratio"});
    decision.factors.push_back({"edf_proven", profile.edfProven ? "true" : "false", "EDF analysis proved schedulable"});
    decision.factors.push_back({"rm_proven", profile.rmProven ? "true" : "false", "RM analysis proved schedulable"});
    decision.factors.push_back({"core_count", std::to_string(profile.coreCount), "Number of simulated cores"});
    decision.factors.push_back({"selected_policy", hybridPolicyName(decision.selectedPolicy), "Final policy selection"});

    // Real-time safety: only true if the selected real-time policy was PROVEN schedulable
    if (isRealTimePolicy(decision.selectedPolicy)) {
        if (decision.selectedPolicy == HybridPolicy::EDF) {
            decision.realTimeSafe = profile.edfProven;
        } else if (decision.selectedPolicy == HybridPolicy::RATE_MONOTONIC) {
            decision.realTimeSafe = profile.rmProven;
        }
    } else {
        decision.realTimeSafe = !profile.realTimePresent;
    }

    return decision;
}

SchedulingRecommendation HybridDecision::toSchedulingRecommendation() const {
    SchedulingRecommendation rec;
    switch (selectedPolicy) {
        case HybridPolicy::FCFS: rec.scheduler = RecommendedScheduler::FCFS; break;
        case HybridPolicy::SJF: rec.scheduler = RecommendedScheduler::SJF; break;
        case HybridPolicy::PRIORITY: rec.scheduler = RecommendedScheduler::PRIORITY; break;
        case HybridPolicy::ROUND_ROBIN: rec.scheduler = RecommendedScheduler::ROUND_ROBIN; break;
        case HybridPolicy::EDF: rec.scheduler = RecommendedScheduler::EDF; break;
        case HybridPolicy::RATE_MONOTONIC: rec.scheduler = RecommendedScheduler::RATE_MONOTONIC; break;
        case HybridPolicy::PER_CORE:
        case HybridPolicy::NONE: rec.scheduler = RecommendedScheduler::NONE; break;
    }
    rec.realTimeSafe = realTimeSafe;
    rec.reason = reason;
    return rec;
}

// ----------------------------------------------------------------------------
// Scheduler factory
// ----------------------------------------------------------------------------

std::unique_ptr<Scheduler> makeHybridScheduler(HybridPolicy policy) {
    switch (policy) {
        case HybridPolicy::FCFS:
            return std::make_unique<FCFSScheduler>();
        case HybridPolicy::SJF:
            return std::make_unique<SJFScheduler>();
        case HybridPolicy::PRIORITY:
            return std::make_unique<PriorityScheduler>();
        case HybridPolicy::ROUND_ROBIN:
            return std::make_unique<RoundRobinScheduler>(2);
        case HybridPolicy::EDF:
            return std::make_unique<EDFScheduler>();
        case HybridPolicy::RATE_MONOTONIC:
            return std::make_unique<RMScheduler>();
        case HybridPolicy::PER_CORE:
        case HybridPolicy::NONE:
            return nullptr;
    }
    return nullptr;
}

// ----------------------------------------------------------------------------
// Phase 13: explain core policy assignment
// ----------------------------------------------------------------------------

std::string explainCorePolicyAssignment(const WorkloadProfile& profile, std::size_t coreCount) {
    std::ostringstream s;

    s << "Core policy assignment (" << coreCount << " cores):\n";

    for (std::size_t core = 0; core < coreCount; ++core) {
        HybridPolicy policy = (core < profile.perCorePolicy.size()) ? profile.perCorePolicy[core] : HybridPolicy::FCFS;
        s << "  Core " << core << ": " << hybridPolicyName(policy);

        // Add justification based on per-core profile
        bool overloaded = profile.hasUtilization && profile.totalUtilization > 1.0;

        if (policy == HybridPolicy::FCFS) {
            s << ": FCFS, simple low-overhead";
            if (overloaded) { s << " (overload mode)"; }
        } else if (policy == HybridPolicy::SJF) {
            s << ": SJF, minimizes I/O-bound wait";
            if (profile.perCoreIoExecution.size() > core && profile.perCoreCpuExecution.size() > core) {
                long long cpu = profile.perCoreCpuExecution[core];
                long long io = profile.perCoreIoExecution[core];
                if (io > 0 && io > cpu) {
                    double ratio = static_cast<double>(io) / static_cast<double>(cpu + 1);
                    s << ": I/O-dominant ratio=" << std::fixed << std::setprecision(2) << ratio;
                }
            }
        } else if (policy == HybridPolicy::PRIORITY) {
            s << ": Priority, explicit distinct priorities";
            if (profile.hasExplicitPriorities) {
                s << ": " << profile.taskCount << " tasks with priorities";
            }
        } else if (policy == HybridPolicy::ROUND_ROBIN) {
            s << ": Round Robin, fair time-sharing";
            if (profile.perCoreIoExecution.size() > core && profile.perCoreCpuExecution.size() > core) {
                long long cpu = profile.perCoreCpuExecution[core];
                long long io = profile.perCoreIoExecution[core];
                if (io > 0 && cpu > 0) {
                    double ratio = static_cast<double>(io) / static_cast<double>(cpu + 1);
                    s << ": mixed ratio=" << std::fixed << std::setprecision(2) << ratio;
                }
            }
        } else if (policy == HybridPolicy::EDF) {
            s << ": EDF, deadline-sensitive";
            if (profile.edfProven) {
                s << ": proved schedulable";
            } else if (profile.edfSchedulable) {
                s << ": inconclusive, deadline pressure present";
            }
            if (profile.avgDeadlinePressure > 0) {
                s << ": pressure=" << std::fixed << std::setprecision(3) << profile.avgDeadlinePressure;
            }
        } else if (policy == HybridPolicy::RATE_MONOTONIC) {
            s << ": RM, periodic implicit-deadline";
            if (profile.rmProven) {
                s << ": proved schedulable";
            } else if (profile.rmSchedulable) {
                s << ": inconclusive, periodic tasks";
            }
            if (profile.allPeriodicRealTime) {
                s << ": all periodic real-time";
            }
            if (!overloaded) {
                s << ": U<1 RM bound";
            }
        } else if (policy == HybridPolicy::NONE) {
            s << ": None, empty workload";
        }

        s << "\n";
    }

    return s.str();
}

std::string policyJustification(HybridPolicy policy, const WorkloadProfile& profile) {
    std::ostringstream s;

    bool overloaded = profile.hasUtilization && profile.totalUtilization > 1.0;

    switch (policy) {
        case HybridPolicy::FCFS: {
            s << "FCFS: simple, low overhead";
            if (overloaded) { s << " (overload mode)"; }
            break;
        }
        case HybridPolicy::SJF: {
            s << "SJF: minimizes wait time for I/O-bound work";
            if (profile.totalIoExecution > profile.totalCpuExecution) {
                double ratio = static_cast<double>(profile.totalIoExecution) / static_cast<double>(profile.totalCpuExecution + 1);
                s << ": I/O-bound dominant (ratio=";
                s << std::fixed << std::setprecision(2) << ratio << ")";
            }
            break;
        }
        case HybridPolicy::PRIORITY: {
            s << "Priority: explicit distinct priorities present";
            if (profile.hasExplicitPriorities && profile.prioritiesDistinct) {
                s << ": " << profile.taskCount << " tasks with distinct priorities";
            }
            break;
        }
        case HybridPolicy::ROUND_ROBIN: {
            s << "Round Robin: fair time-sharing for mixed workloads";
            if (profile.totalIoExecution > 0 && profile.totalCpuExecution > 0) {
                double ratio = static_cast<double>(profile.totalIoExecution) / static_cast<double>(profile.totalCpuExecution + profile.totalIoExecution + 1);
                s << ": mixed CPU/IO ratio=";
                s << std::fixed << std::setprecision(2) << ratio;
            }
            break;
        }
        case HybridPolicy::EDF: {
            s << "EDF: deadline-sensitive work";
            if (profile.edfProven) {
                s << ": EDF proved schedulable";
            } else if (profile.edfSchedulable) {
                s << ": inconclusive but EDF preferred for deadline pressure";
            }
            if (profile.avgDeadlinePressure > 0) {
                s << ": avg deadline pressure=";
                s << std::fixed << std::setprecision(3) << profile.avgDeadlinePressure;
            }
            break;
        }
        case HybridPolicy::RATE_MONOTONIC: {
            s << "Rate Monotonic: proven periodic implicit-deadline real-time";
            if (profile.rmProven) {
                s << ": RM proved schedulable";
            } else if (profile.rmSchedulable) {
                s << ": inconclusive but RM preferred for periodic tasks";
            }
            if (profile.allPeriodicRealTime) {
                s << ": all tasks periodic real-time";
            }
            if (!overloaded) {
                s << ": not overloaded (U<1 for RM bound)";
            }
            break;
        }
        case HybridPolicy::PER_CORE: {
            s << "Per-core policies: see each core's assigned scheduler";
            break;
        }
        case HybridPolicy::NONE: {
            s << "NONE: empty workload or no policy matched";
            break;
        }
        default: {
            s << "Unknown policy";
            break;
        }
    }

    return s.str();
}

} // namespace ahs
