#include "report.h"

#include "terminal.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace ctl {
namespace report {

using ctl::at;
using ctl::boolOf;
using ctl::doubleOf;
using ctl::eventTypeName;
using ctl::intOf;
using ctl::pct;
using ctl::stringOf;
using ctl::taskLabel;

namespace {

// U+2588 FULL BLOCK / U+2591 LIGHT SHADE / U+00B7 MIDDLE DOT / U+00BC...
constexpr const char* kBlock = "\xe2\x96\x88";   // CPU burst (timeline, bars)
constexpr const char* kIdleDot = " ";             // idle cell (timeline)
constexpr const char* kIoWave = "~";             // I/O wait cell (timeline)
constexpr const char* kArrow = "\xe2\x94\x80";   // box-drawing horizontal
constexpr const char* kArrowHead = "\xe2\x96\xba";  // ►

const JsonValue* execution(const JsonValue& doc) {
    return at(doc, {"execution"});
}

const JsonValue* recordedEvents(const JsonValue& doc) {
    const JsonValue* exec = execution(doc);
    if (exec == nullptr) {
        return nullptr;
    }
    const JsonValue* events = at(*exec, {"events"});
    if (events == nullptr || !events->isArray()) {
        return nullptr;
    }
    return events;
}

long long coreCountOf(const JsonValue& doc) {
    return intOf(at(doc, {"core_count"}), 0);
}

std::string verdictText(bool ok, const char* okText, const char* noText) {
    return ok ? okText : noText;
}

// ---------------------------------------------------------------------------
// Task definitions (authoritative workload snapshot)
// ---------------------------------------------------------------------------

struct PhasePlan {
    std::string type;  // "CPU" | "IO"
    long long duration = 0;
};

struct TaskInfo {
    long long id = 0;
    long long arrival = 0;
    long long priority = 0;
    long long deadline = 0;
    long long period = 0;
    long long wcet = 0;
    long long cpu = 0;
    long long io = 0;
    std::vector<PhasePlan> phases;
};

std::vector<TaskInfo> tasksOf(const JsonValue& doc) {
    std::vector<TaskInfo> tasks;
    const JsonValue* list = at(doc, {"workload", "tasks"});
    if (list == nullptr || !list->isArray()) {
        return tasks;
    }
    for (const JsonValue& entry : *list->asArray()) {
        TaskInfo task;
        task.id = intOf(entry.find("id"), -1);
        task.arrival = intOf(entry.find("arrival"));
        task.priority = intOf(entry.find("priority"));
        task.deadline = intOf(entry.find("deadline"));
        task.period = intOf(entry.find("period"));
        task.wcet = intOf(entry.find("wcet"));
        task.cpu = intOf(entry.find("cpu_demand"));
        task.io = intOf(entry.find("io_demand"));
        const JsonValue* phases = entry.find("phases");
        if (phases != nullptr && phases->isArray()) {
            for (const JsonValue& phase : *phases->asArray()) {
                PhasePlan plan;
                plan.type = stringOf(phase.find("type"), "CPU");
                plan.duration = intOf(phase.find("duration"));
                task.phases.push_back(plan);
            }
        }
        if (task.id >= 0) {
            tasks.push_back(task);
        }
    }
    return tasks;
}

std::map<long long, long long> deadlinesOf(const std::vector<TaskInfo>& tasks) {
    std::map<long long, long long> deadlines;
    for (const TaskInfo& task : tasks) {
        deadlines[task.id] = task.deadline;
    }
    return deadlines;
}

std::string phasePlanText(const TaskInfo& task) {
    std::vector<std::string> parts;
    for (const PhasePlan& phase : task.phases) {
        std::string type = phase.type;
        std::transform(type.begin(), type.end(), type.begin(),
                       [](unsigned char c) {
                           return static_cast<char>(std::tolower(c));
                       });
        parts.push_back(type + ":" + std::to_string(phase.duration));
    }
    return ctl::joined(parts, " ");
}

// ---------------------------------------------------------------------------
// Deterministic reconstruction of bursts / I/O waits from the recorded trace
// ---------------------------------------------------------------------------

struct Burst {
    long long task = 0;
    long long start = 0;
    long long end = 0;
    long long core = 0;
};

struct IoWait {
    long long task = 0;
    long long start = 0;
    long long end = 0;
};

const std::vector<Burst> kEmptyBursts;
const std::vector<IoWait> kEmptyIoWaits;

struct DerivedExecution {
    // Per core: CPU bursts. Per task: CPU bursts and I/O waits.
    std::vector<std::vector<Burst>> coreBusy;
    std::map<long long, std::vector<Burst>> taskCpu;
    std::map<long long, std::vector<IoWait>> taskIo;
    // Final per-core state after the last recorded event.
    std::vector<int> endRunTask;    // -1 when idle at the end
    std::vector<long long> endRunStart;
    long long lastEventTime = 0;
    bool valid = false;
};

DerivedExecution deriveExecution(const JsonValue& doc,
                                 const std::vector<TaskInfo>& tasks) {
    DerivedExecution derived;
    const std::size_t cores = static_cast<std::size_t>(coreCountOf(doc));
    derived.coreBusy.assign(cores, {});
    derived.endRunTask.assign(cores, -1);
    derived.endRunStart.assign(cores, 0);

    std::vector<long long> openStart(cores, -1);
    std::vector<long long> openTask(cores, -1);
    std::map<long long, long long> runningCore;  // task -> core
    std::map<long long, long long> ioStart;      // task -> io start

    const JsonValue* events = recordedEvents(doc);
    if (events == nullptr) {
        return derived;
    }

    auto closeBurst = [&](long long task, long long time) {
        const auto found = runningCore.find(task);
        if (found == runningCore.end()) {
            return;
        }
        const std::size_t c = static_cast<std::size_t>(found->second);
        if (c < derived.coreBusy.size() && openStart[c] >= 0) {
            Burst burst;
            burst.task = task;
            burst.start = openStart[c];
            burst.end = time > openStart[c] ? time : openStart[c] + 1;
            burst.core = found->second;
            derived.coreBusy[c].push_back(burst);
            derived.taskCpu[task].push_back(burst);
        }
        openStart[c] = -1;
        openTask[c] = -1;
        runningCore.erase(found);
    };

    for (const JsonValue& event : *events->asArray()) {
        const std::string type = stringOf(at(event, {"type"}));
        const long long time = intOf(at(event, {"time"}));
        const long long task = intOf(at(event, {"task"}), -1);
        const long long core = intOf(at(event, {"core"}), -1);
        derived.lastEventTime = std::max(derived.lastEventTime, time);

        if (type == "CPU" && task >= 0 && core >= 0) {
            const std::size_t c = static_cast<std::size_t>(core);
            if (openStart[c] >= 0) {
                closeBurst(openTask[c], time);
            }
            runningCore[task] = core;
            openStart[c] = time;
            openTask[c] = task;
        } else if (type == "CPU_COMPLETED" && task >= 0) {
            closeBurst(task, time);
        } else if (type == "PREEMPTED" && task >= 0) {
            closeBurst(task, time);
        } else if (type == "MIGRATED" && task >= 0) {
            closeBurst(task, time);
        } else if (type == "IO" && task >= 0) {
            ioStart[task] = time;
        } else if (type == "IO_COMPLETED" && task >= 0) {
            const auto found = ioStart.find(task);
            if (found != ioStart.end()) {
                IoWait wait;
                wait.task = task;
                wait.start = found->second;
                wait.end = time > found->second ? time : found->second + 1;
                derived.taskIo[task].push_back(wait);
                ioStart.erase(found);
            }
        } else if (type == "COMPLETED" && task >= 0) {
            closeBurst(task, time);
            ioStart.erase(task);
        }
    }

    for (std::size_t c = 0; c < cores; ++c) {
        if (openStart[c] >= 0) {
            derived.endRunTask[c] = static_cast<int>(openTask[c]);
            derived.endRunStart[c] = openStart[c];
        }
    }
    derived.valid = true;
    return derived;
}

// ---------------------------------------------------------------------------
// Ready-queue snapshots reconstructed from the recorded event stream
// ---------------------------------------------------------------------------

struct QueueSnapshot {
    long long t = 0;
    std::string trigger;
    std::vector<long long> ready;  // sorted by deadline for presentation
};

std::vector<QueueSnapshot> readySnapshots(
    const JsonValue& doc,
    const std::map<long long, long long>& deadlines) {
    std::vector<QueueSnapshot> snapshots;
    const JsonValue* events = recordedEvents(doc);
    if (events == nullptr) {
        return snapshots;
    }

    std::set<long long> ready;
    std::set<long long> io;
    std::set<long long> running;

    auto capture = [&](long long t, const std::string& trigger) {
        QueueSnapshot snapshot;
        snapshot.t = t;
        snapshot.trigger = trigger;
        for (long long task : ready) {
            snapshot.ready.push_back(task);
        }
        std::sort(snapshot.ready.begin(), snapshot.ready.end(),
                  [&](long long a, long long b) {
                      const auto da = deadlines.find(a);
                      const auto db = deadlines.find(b);
                      const long long va =
                          da == deadlines.end() ? a : da->second;
                      const long long vb =
                          db == deadlines.end() ? b : db->second;
                      return va != vb ? va < vb : a < b;
                  });
        if (!snapshots.empty()) {
            const QueueSnapshot& previous = snapshots.back();
            if (previous.t == snapshot.t &&
                previous.ready == snapshot.ready) {
                return;
            }
        }
        snapshots.push_back(std::move(snapshot));
    };

    for (const JsonValue& event : *events->asArray()) {
        const std::string type = stringOf(at(event, {"type"}));
        const long long time = intOf(at(event, {"time"}));
        const long long task = intOf(at(event, {"task"}), -1);
        if (task < 0) {
            continue;
        }
        if (type == "ARRIVED") {
            ready.insert(task);
            capture(time, "after " + taskLabel(task) + " ARRIVED");
        } else if (type == "CPU") {
            const long long core = intOf(at(event, {"core"}), -1);
            if (core >= 0) {
                running.insert(task);
            }
            ready.erase(task);
        } else if (type == "CPU_COMPLETED") {
            running.erase(task);
        } else if (type == "IO") {
            io.insert(task);
        } else if (type == "IO_COMPLETED") {
            io.erase(task);
            ready.insert(task);
            capture(time, "after " + taskLabel(task) + " I/O completed");
        } else if (type == "COMPLETED") {
            ready.erase(task);
            io.erase(task);
            running.erase(task);
        } else if (type == "PREEMPTED") {
            running.erase(task);
            ready.insert(task);
            capture(time, "after " + taskLabel(task) + " PREEMPTED");
        }
    }

    if (snapshots.empty()) {
        return snapshots;
    }

    // Keep a bounded, evenly spaced set for display.
    if (snapshots.size() > 8) {
        std::vector<QueueSnapshot> selected;
        selected.push_back(snapshots.front());
        const std::size_t n = snapshots.size();
        const std::size_t step = (n - 2) / 6 + 1;
        for (std::size_t i = step; i + 1 < n && selected.size() < 7; i += step) {
            selected.push_back(snapshots[i]);
        }
        selected.push_back(snapshots.back());
        snapshots = selected;
    }
    return snapshots;
}

std::string readyChain(const std::vector<long long>& ready) {
    if (ready.empty()) {
        return "(queue empty)";
    }
    std::ostringstream out;
    out << "HEAD ->";
    for (long long task : ready) {
        out << " [" << taskLabel(task) << "] ->";
    }
    out << " TAIL";
    return out.str();
}

// ---------------------------------------------------------------------------
// Timeline (Gantt-like) rendering
// ---------------------------------------------------------------------------

std::string timelineBar(const std::vector<Burst>& bursts, long long cells,
                        long long scale, const std::string& cpuCell,
                        const std::string& idleCell,
                        const std::vector<IoWait>& ioWaits,
                        const std::string& ioCell = kIoWave) {
    // CPU, I/O and idle are intentionally rendered as different states.
    // Only recorded engine events are used; the submitted phase plan is
    // never treated as proof that execution occurred.
    std::string bar;
    for (long long i = 0; i < cells; ++i) {
        const long long from = i * scale;
        const long long to = (i + 1) * scale;
        bool cpu = false;
        bool io = false;

        for (const Burst& burst : bursts) {
            if (burst.start < to && burst.end > from) {
                cpu = true;
                break;
            }
        }

        if (!cpu) {
            for (const IoWait& wait : ioWaits) {
                if (wait.start < to && wait.end > from) {
                    io = true;
                    break;
                }
            }
        }

        if (cpu) {
            bar += cpuCell;
        } else if (io) {
            bar += ioCell;
        } else {
            bar += idleCell;
        }
    }
    return bar;
}

std::string burstSummary(const std::vector<Burst>& bursts) {
    std::vector<std::string> parts;
    for (const Burst& burst : bursts) {
        parts.push_back(taskLabel(burst.task) + "[" +
                        std::to_string(burst.start) + "," +
                        std::to_string(burst.end) + ")");
    }
    return ctl::joined(parts, " ");
}

void printTimeline(const JsonValue& doc, const DerivedExecution& derived,
                   const std::vector<TaskInfo>& tasks) {
    std::cout << std::endl;
    std::cout << "REPLAYED FROM RECORDED ENGINE EVENTS - deterministic "
                 "execution spans"
              << std::endl;
    std::cout << "Legend: " << kBlock
              << " = CPU execution (RECORDED)   " << kIoWave
              << " = I/O wait (RECORDED)   "
              << "(space) = idle / no recorded activity" << std::endl;
    std::cout << "Core bars show CPU only; task bars distinguish CPU from I/O."
              << std::endl;

    const long long total =
        execution(doc) != nullptr
            ? intOf(at(*execution(doc), {"total_time"}))
            : 0;
    if (total <= 0) {
        std::cout << "(no executed timeline - total time is zero)" << std::endl;
        return;
    }
    const long long scale = std::max<long long>(1, (total + 59) / 60);
    const long long cells = (total + scale - 1) / scale;

    // Ruler with tick labels at multiples of 5 ticks.
    std::string ruler(7, ' ');
    ruler += "|";
    for (long long i = 0; i < cells; ++i) {
        ruler += ' ';
    }
    ruler += "|";
    const std::string tick = std::to_string(total);
    ruler.replace(ruler.size() - tick.size() - 1, tick.size(), tick);

    std::ostringstream labels;
    labels << "T      ";
    for (long long tickValue = 5; tickValue < total; tickValue += 5) {
        labels << " " << std::setw(4) << tickValue;
    }

    std::cout << "Scale   : 1 character = " << scale << " tick(s)"
              << std::endl;
    std::cout << ruler << std::endl;

    const std::size_t cores = derived.coreBusy.size();
    for (std::size_t c = 0; c < cores; ++c) {
        const std::string bar =
            timelineBar(derived.coreBusy[c], cells, scale, kBlock, kIdleDot,
                        {});
        std::cout << "Core " << c << "  |" << bar << "|  "
                  << burstSummary(derived.coreBusy[c]) << std::endl;
    }
    for (const TaskInfo& task : tasks) {
        const auto cpuFound = derived.taskCpu.find(task.id);
        const auto ioFound = derived.taskIo.find(task.id);
        const std::vector<Burst>& cpuBursts =
            cpuFound != derived.taskCpu.end() ? cpuFound->second
                                              : kEmptyBursts;
        const std::vector<IoWait>& ioWaits =
            ioFound != derived.taskIo.end() ? ioFound->second : kEmptyIoWaits;
        const std::string bar =
            timelineBar(cpuBursts, cells, scale, kBlock, kIdleDot, ioWaits);
        std::cout << taskLabel(task.id) << "    |" << bar << "|" << std::endl;
    }
}

// ---------------------------------------------------------------------------
// Classification / analysis / recommendation helpers
// ---------------------------------------------------------------------------

void printNotAvailableEngine(const std::string& what,
                             const std::string& remediation) {
    std::cout << "NOT AVAILABLE FROM ENGINE" << std::endl;
    if (!what.empty()) {
        std::cout << "The recorded run did not produce " << what << "."
                  << std::endl;
    }
    if (!remediation.empty()) {
        std::cout << "Remedy: " << remediation << std::endl;
    }
}

// ---------------------------------------------------------------------------
// Comparison scoring (presentation-level, identical to the dashboard)
// ---------------------------------------------------------------------------

double metricMax(const std::vector<ComparisonRow>& rows, long long key) {
    double maximum = 0;
    for (const ComparisonRow& row : rows) {
        const double value =
            key == 0
                ? static_cast<double>(row.deadlineMisses)
                : key == 1
                      ? static_cast<double>(row.totalTime)
                      : key == 2
                            ? static_cast<double>(row.migrations)
                            : key == 3
                                  ? static_cast<double>(row.steals)
                                  : static_cast<double>(row.contextSwitches);
        if (value > maximum) {
            maximum = value;
        }
    }
    return maximum > 0 ? maximum : 1.0;
}

double utilizationMax(const std::vector<ComparisonRow>& rows) {
    double maximum = 0;
    for (const ComparisonRow& row : rows) {
        if (row.capacityUtilization > maximum) {
            maximum = row.capacityUtilization;
        }
    }
    return maximum > 0 ? maximum : 1.0;
}

double scoreRow(const ComparisonRow& row,
                const std::vector<ComparisonRow>& rows) {
    // Identical weighted scoring to the Phase 21 dashboard comparison lab
    // (deadlineMisses 40, totalTime 25, migrations 10, steals 10,
    // contextSwitches 5, capacityUtilization 10). Lower is better.
    const double missesMax = metricMax(rows, 0);
    const double timeMax = metricMax(rows, 1);
    const double migrationsMax = metricMax(rows, 2);
    const double stealsMax = metricMax(rows, 3);
    const double switchesMax = metricMax(rows, 4);
    const double utilizationMaxValue = utilizationMax(rows);
    return 40.0 * row.deadlineMisses / missesMax +
           25.0 * row.totalTime / timeMax +
           10.0 * row.migrations / migrationsMax +
           10.0 * row.steals / stealsMax +
           5.0 * row.contextSwitches / switchesMax +
           10.0 * (1.0 - row.capacityUtilization / utilizationMaxValue);
}

// ---------------------------------------------------------------------------
// Report eligibility helpers (single source of truth for scheduler naming is
// shared with the engine: src/application/SchedulerNames.h).
// ---------------------------------------------------------------------------

bool schedulerNeedsGedfAnalysis(const std::string& scheduler) {
    return scheduler == "phase16" || scheduler == "phase17" ||
           scheduler == "gedf" || scheduler == "g-edf" ||
           scheduler == "global-edf";
}

bool schedulerNeedsPositivePeriods(const std::string& scheduler) {
    return scheduler == "adaptive" || scheduler == "edf" ||
           scheduler == "rm" || schedulerNeedsGedfAnalysis(scheduler);
}

bool allTasksHavePositivePeriods(const JsonValue& doc) {
    const JsonValue* list = at(doc, {"workload", "tasks"});
    if (list == nullptr || !list->isArray()) {
        return true;
    }
    for (const JsonValue& entry : *list->asArray()) {
        if (intOf(entry.find("period")) <= 0) {
            return false;
        }
    }
    return true;
}

std::string workloadTypeLabel(const JsonValue& doc,
                              const std::vector<TaskInfo>& tasks) {
    // Whether every task declares the periodic real-time attributes
    // (period > 0 and deadline > 0) the schedulability analyzers require.
    std::size_t realTime = 0;
    for (const TaskInfo& task : tasks) {
        if (task.period > 0 && task.deadline > 0) {
            ++realTime;
        }
    }
    if (!tasks.empty() && realTime == tasks.size()) {
        return "REAL-TIME (PERIODIC)";
    }
    if (realTime > 0) {
        return "MIXED REAL-TIME / APERIODIC";
    }
    return "BEST-EFFORT (no real-time attributes)";
}

}  // namespace

// ---------------------------------------------------------------------------
// Public interface
// ---------------------------------------------------------------------------

bool executionSkipped(const JsonValue& doc) {
    const JsonValue* exec = execution(doc);
    if (exec == nullptr) {
        return true;
    }
    const JsonValue* skipped = at(*exec, {"skipped"});
    return skipped != nullptr && boolOf(skipped);
}

std::string reportEligibilityFailure(const JsonValue& doc) {
    const std::string scheduler = stringOf(at(doc, {"scheduler"}), "-");
    const long long taskCount =
        intOf(at(doc, {"workload", "task_count"}), 0);

    // Order matters: the first rejecting condition is the reported one.
    const std::string noMode = stringOf(at(doc, {"mode"}), "");
    if (noMode.empty()) {
        return "the recorded document carries no engine mode - the experiment "
               "did not run through the engine";
    }
    if (scheduler.empty() || scheduler == "-") {
        return "the recorded document carries no scheduler - the experiment "
               "did not run";
    }
    if (taskCount < 1) {
        return "the recorded workload is empty - the engine never executes an "
               "empty workload";
    }
    if (schedulerNeedsPositivePeriods(scheduler) &&
        !allTasksHavePositivePeriods(doc)) {
        return "real-time schedulability analysis requires period > 0 for "
               "every task";
    }
    if (schedulerNeedsGedfAnalysis(scheduler) &&
        at(doc, {"analysis", "gedf"}) == nullptr) {
        return "the G-EDF scheduler requires the G-EDF schedulability "
               "analysis, which the recorded run did not produce";
    }
    if (scheduler == "adaptive") {
        const JsonValue* classification = at(doc, {"adaptive", "classification"});
        const bool classified =
            classification != nullptr &&
            boolOf(at(*classification, {"valid"}));
        const JsonValue* recommendation = at(doc, {"adaptive", "recommendation"});
        if (!classified) {
            return "the adaptive scheduler requires the engine workload "
                   "classification, which the recorded run did not produce";
        }
        if (recommendation == nullptr) {
            return "the adaptive scheduler requires the engine adaptive "
                   "recommendation, which the recorded run did not produce";
        }
    }
    return std::string();
}

std::vector<ComparisonRow> buildComparison(const ApiRunner& runner,
                                           const std::vector<std::string>&
                                               schedulers,
                                           long long cores,
                                           std::ostream& log,
                                           bool silent) {
    std::vector<ComparisonRow> rows;
    for (const std::string& scheduler : schedulers) {
        std::ostringstream progress;
        const ApiRunResult result = runner(scheduler, cores);
        ComparisonRow row;
        row.scheduler = scheduler;
        if (!result.ok) {
            row.error = true;
            row.message = result.code.empty()
                              ? (result.transportError.empty()
                                     ? ("HTTP " + std::to_string(result.status))
                                     : result.transportError)
                              : result.code + " " + result.field;
            if (!silent) {
                progress << "  " << scheduler << " -> ERROR (" << row.message
                         << ")";
            }
            rows.push_back(row);
            log << progress.str() << std::endl;
            continue;
        }
        const JsonValue& parsed = result.document;
        row.resolved = stringOf(at(parsed, {"scheduler"}));
        const JsonValue* exec = execution(parsed);
        if (exec != nullptr && at(*exec, {"skipped"}) != nullptr &&
            boolOf(at(*exec, {"skipped"}))) {
            row.skipped = true;
            row.message = stringOf(at(*exec, {"reason"}));
            if (!silent) {
                progress << "  " << scheduler << " -> SKIPPED ("
                         << row.message << ")";
            }
            rows.push_back(row);
            log << progress.str() << std::endl;
            continue;
        }
        row.evaluable = true;
        row.deadlineMisses =
            exec != nullptr ? intOf(at(*exec, {"deadlines", "missed"})) : 0;
        row.totalTime =
            exec != nullptr ? intOf(at(*exec, {"total_time"})) : 0;
        row.capacityUtilization =
            exec != nullptr
                ? doubleOf(at(*exec, {"capacity_utilization"}))
                : 0.0;
        row.completed =
            exec != nullptr && at(*exec, {"completions"}) != nullptr
                ? static_cast<long long>(at(*exec, {"completions"})->size())
                : 0;
        row.migrations =
            exec != nullptr ? intOf(at(*exec, {"totals", "migrations"})) : 0;
        row.steals =
            exec != nullptr ? intOf(at(*exec, {"totals", "steals"})) : 0;
        row.contextSwitches =
            exec != nullptr
                ? intOf(at(*exec, {"totals", "context_switches"}))
                : 0;
        if (!silent) {
            progress << "  " << scheduler << " -> done (t=" << row.totalTime
                     << ", misses=" << row.deadlineMisses << ")";
        }
        rows.push_back(row);
        log << progress.str() << std::endl;
    }
    return rows;
}

void printComparisonOutcome(const std::vector<ComparisonRow>& rows,
                            std::ostream& out) {
    // Score every evaluable run up front (identical weighted scoring as the
    // dashboard) so the suitability column is derived deterministically.
    std::vector<double> scores(rows.size(), 0.0);
    double bestScore = 0;
    bool haveBest = false;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (!rows[i].evaluable) {
            continue;
        }
        const double score = scoreRow(rows[i], rows);
        scores[i] = score;
        if (!haveBest || score < bestScore) {
            bestScore = score;
            haveBest = true;
        }
    }

    auto suitabilityOf = [&](std::size_t i) -> std::string {
        if (!rows[i].evaluable) {
            return "N/A";
        }
        if (haveBest &&
            scores[i] <= bestScore + std::max(0.02 * bestScore, 0.0001)) {
            return "BEST";
        }
        return rows[i].deadlineMisses > 0 ? "UNSUITABLE" : "SUITABLE";
    };

    out << std::endl;
    out << "RESULTS (authoritative API runs of the same workload)" << std::endl;
    out << ctl::term::rule() << std::endl;
    out << "scheduler           time   util     miss  migr  steal  "
           "switch  done  suit"
        << std::endl;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const ComparisonRow& row = rows[i];
        const std::string displayName = ctl::schedulerDisplayName(row.scheduler);
        if (!row.evaluable) {
            out << std::setw(19) << std::left << displayName
                << (row.error ? "ERROR" : "SKIPPED") << std::endl;
            continue;
        }
        std::ostringstream util;
        util << std::fixed << std::setprecision(0)
             << (row.capacityUtilization * 100.0) << "%";
        out << std::setw(19) << std::left << displayName
            << std::setw(8) << std::right << row.totalTime << " "
            << std::setw(7) << std::right << util.str() << " "
            << std::setw(6) << std::right << row.deadlineMisses << " "
            << std::setw(6) << std::right << row.migrations << " "
            << std::setw(7) << std::right << row.steals << " "
            << std::setw(8) << std::right << row.contextSwitches << " "
            << std::setw(6) << std::right << row.completed << " "
            << suitabilityOf(i) << std::endl;
    }

    out << "Suitability: BEST = top weighted score (ties within the 2% "
           "tolerance);"
        << std::endl;
    out << "             SUITABLE = NO deadline misses; UNSUITABLE = "
           "deadline miss(es); N/A = not evaluable."
        << std::endl;

    std::vector<const ComparisonRow*> evaluated;
    evaluated.reserve(rows.size());
    for (const ComparisonRow& row : rows) {
        if (row.evaluable) {
            evaluated.push_back(&row);
        }
    }
    if (evaluated.size() < 2) {
        out << std::endl;
        out << "BEST FOR THIS WORKLOAD : (not determinable - fewer "
               "than two evaluable runs)"
            << std::endl;
        return;
    }

    std::size_t bestIndex = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].evaluable && scores[i] == bestScore) {
            bestIndex = i;
            break;
        }
    }
    double runnerScore = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].evaluable && i != bestIndex) {
            runnerScore = scores[i];
            break;
        }
    }
    const ComparisonRow& best = rows[bestIndex];
    const bool tie =
        runnerScore - bestScore <= std::max(0.02 * bestScore, 0.0001);

    out << std::endl;
    out << "BEST FOR THIS WORKLOAD" << std::endl;
    out << ctl::term::rule() << std::endl;
    if (tie) {
        std::size_t otherIndex = 0;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].evaluable && i != bestIndex) {
                otherIndex = i;
                break;
            }
        }
        out << "Tie between " << ctl::schedulerDisplayName(best.scheduler)
            << " and " << ctl::schedulerDisplayName(rows[otherIndex].scheduler)
            << " (weighted scores within the 2% tolerance)." << std::endl;
    } else {
        out << "Scheduler : " << ctl::schedulerDisplayName(best.scheduler) << std::endl;
        out << "Score     : " << std::fixed << std::setprecision(1)
            << (100.0 - bestScore) << "%" << std::endl;
        out << "Why       : deterministic workload-specific comparison of "
               "authoritative"
            << std::endl;
        out << "             results (deadline misses 40%, execution time 25%, "
               "migrations"
            << std::endl;
        out << "             10%, work stealing 10%, context switches 5%, "
               "capacity"
            << std::endl;
        out << "             utilization 10%) - lower raw score is better."
            << std::endl;
        out << "             This is a deterministic score for THIS WORKLOAD AND "
               "CONFIGURATION,"
            << std::endl;
        out << "             not a claim of universal scheduler superiority."
            << std::endl;
    }
}

// ---------------------------------------------------------------------------
// Section renderers
// ---------------------------------------------------------------------------

void renderSystemStatus(const JsonValue& doc, const std::vector<TaskInfo>& tasks) {
    std::cout << ctl::term::section(1, "SYSTEM STATUS") << std::endl;
    const bool skipped = executionSkipped(doc);
    std::cout << "Engine        : "
              << (skipped ? "SKIPPED" : "COMPLETE (batch engine; no live "
                                        "RUNNING window)")
              << std::endl;
    std::cout << "Experiment ID : "
              << stringOf(at(doc, {"experiment_id"}), "-") << std::endl;
    const std::string schedulerIdentifier = stringOf(at(doc, {"scheduler"}), "-");
    std::cout << "Scheduler     : "
              << (schedulerIdentifier == "-" ? "-" : ctl::schedulerDisplayName(schedulerIdentifier)) << std::endl;
    std::cout << "Requested mode: "
              << stringOf(at(doc, {"mode"}), "-") << std::endl;
    std::cout << "Cores         : " << coreCountOf(doc) << std::endl;
    std::cout << "Tasks         : "
              << intOf(at(doc, {"workload", "task_count"})) << std::endl;
    if (!skipped) {
        const JsonValue* exec = execution(doc);
        std::cout << "Simulation    : t=0 .. t="
                  << intOf(at(*exec, {"total_time"})) << std::endl;
        const JsonValue* queue = at(*exec, {"queue"});
        if (queue != nullptr) {
            std::cout << "Ready queue   : "
                      << stringOf(at(*queue, {"mode"})) << " mode"
                      << " (max_ready=" << intOf(at(*queue, {"max_ready"}))
                      << ", enqueues="
                      << intOf(at(*queue, {"successful_enqueues"})) << ")"
                      << std::endl;
        }
    } else {
        const JsonValue* exec = execution(doc);
        std::cout << "Simulation    : (execution skipped)";
        if (exec != nullptr) {
            std::cout << " - " << stringOf(at(*exec, {"reason"}));
        }
        std::cout << std::endl;
    }
    std::cout << "Document      : authoritative API response (stored "
                 "result.json)"
              << std::endl;

    // Eligibility gate snapshot: the report body only renders after the
    // gate passes (checked by the command layer before this section).
    const std::string gateFailure = reportEligibilityFailure(doc);
    std::cout << std::endl;
    std::cout << "REPORT ELIGIBILITY (gate checked before any content)"
              << std::endl;
    if (gateFailure.empty()) {
        std::cout << "  Status    : PASSED" << std::endl;
        std::cout << "  Basis     : engine accepted the request; scheduler '"
                  << ctl::schedulerDisplayName(schedulerIdentifier)
                  << "' executed on " << coreCountOf(doc) << " core(s);"
                  << std::endl;
        std::cout << "               required engine capabilities recorded; "
                     "workload "
                  << intOf(at(doc, {"workload", "task_count"}))
                  << " task(s); periods > 0" << std::endl;
    } else {
        std::cout << "  Status    : REJECTED" << std::endl;
        std::cout << "  Reason    : " << gateFailure << std::endl;
    }
}

void renderWhyAhsRtos() {
    std::cout << std::endl;
    std::cout << ctl::term::section(2, "WHY AHS-RTOS") << std::endl;
    std::cout << "Real-time scheduling is essential for systems requiring "
                 "predictable execution."
              << std::endl;
    std::cout << "AHS-RTOS (Adaptive Hierarchical Scheduler for Real-Time OS) "
                 "provides:"
              << std::endl;
    std::cout << "  - Deterministic task scheduling with real-time guarantees"
              << std::endl;
    std::cout << "  - Global EDF (Earliest Deadline First) for optimal deadline "
                 "compliance"
              << std::endl;
    std::cout << "  - Work-stealing load balancing across multiple cores"
              << std::endl;
    std::cout << "  - Multicore migration support for dynamic task reassignment"
              << std::endl;
    std::cout << "  - Adaptive analysis for workload-specific scheduling decisions"
              << std::endl;
    std::cout << "  - Analysis-driven scheduler recommendations (FCFS, EDF, RM, "
                 "G-EDF)"
              << std::endl;
    std::cout << "This report demonstrates execution results from the AHS-RTOS "
                 "engine,"
              << std::endl;
    std::cout << "which is a real-time scheduling simulator/controller."
              << std::endl;
}

void renderTaskPool(const std::vector<TaskInfo>& tasks) {
    std::cout << std::endl;
    std::cout << ctl::term::section(3, "WORKLOAD")
              << std::endl;
    std::cout << "Operator flow : ahsctl task create -> staged task definition "
                 "-> experiment run -> REST API -> AHS-RTOS engine"
              << std::endl;
    std::cout << "This table is the authoritative workload snapshot carried "
                 "into the experiment."
              << std::endl;
    std::cout << "Runtime states are demonstrated separately from recorded "
                 "engine events in section 12."
              << std::endl;
    std::cout << std::endl;
    std::cout << std::left << std::setw(6) << "Task"
              << std::setw(8) << "Arrival"
              << std::setw(8) << "Period"
              << std::setw(10) << "Priority"
              << std::setw(10) << "Deadline"
              << std::setw(7) << "WCET"
              << std::setw(6) << "CPU"
              << std::setw(6) << "I/O"
              << "Phases" << std::endl;
    for (const TaskInfo& task : tasks) {
        std::cout << std::left << std::setw(6) << taskLabel(task.id)
                  << std::setw(8) << task.arrival
                  << std::setw(8) << task.period
                  << std::setw(10) << task.priority
                  << std::setw(10) << task.deadline
                  << std::setw(7) << task.wcet
                  << std::setw(6) << task.cpu
                  << std::setw(6) << task.io
                  << phasePlanText(task) << std::endl;
    }
}

void renderClassification(const JsonValue& doc,
                          const std::vector<TaskInfo>& tasks) {
    std::cout << std::endl;
    std::cout << ctl::term::section(4, "WORKLOAD ANALYSIS") << std::endl;
    const JsonValue* classification = at(doc, {"adaptive", "classification"});
    const bool engineClassified =
        classification != nullptr && boolOf(at(*classification, {"valid"}));

    if (engineClassified) {
        std::cout << "Classification basis : engine WorkloadClassifier "
                     "(adaptive analysis)"
                  << std::endl;
        std::cout << "Class                : "
                  << stringOf(at(*classification, {"type"})) << std::endl;
        std::cout << "Compute mix          : "
                  << stringOf(at(*classification, {"compute_mix"}))
                  << std::endl;
        const JsonValue* ratio = at(*classification, {"cpu_io_ratio"});
        if (ratio != nullptr) {
            std::cout << "CPU / I/O ratio      : " << std::fixed
                      << std::setprecision(2) << doubleOf(ratio) << std::endl;
        }
        std::cout << "Real-time tasks      : "
                  << (boolOf(at(*classification, {"real_time_present"}))
                          ? "PRESENT"
                          : "NOT PRESENT")
                  << std::endl;
        std::cout << "Periodic tasks       : "
                  << (boolOf(at(*classification, {"periodic_present"}))
                          ? "PRESENT"
                          : "NOT PRESENT")
                  << std::endl;
        std::cout << "Utilization (1 core) : "
                  << pct(doubleOf(at(*classification, {"utilization"})))
                  << std::endl;
    } else {
        std::cout << "Classification basis : CLI-derived from authoritative "
                     "workload metrics"
                  << std::endl;
        std::cout << "                      (the engine WorkloadClassifier "
                     "was not recorded for"
                  << std::endl;
        std::cout << "                       this run; run 'ahsctl workload "
                     "classify' or record"
                  << std::endl;
        std::cout << "                       with scheduler 'adaptive' for "
                     "the engine label)"
                  << std::endl;
        std::cout << "CPU demand           : "
                  << intOf(at(doc, {"workload", "cpu_demand"})) << std::endl;
        std::cout << "I/O demand           : "
                  << intOf(at(doc, {"workload", "io_demand"})) << std::endl;
        const JsonValue* ratio = at(doc, {"workload", "cpu_io_ratio"});
        if (ratio != nullptr) {
            std::cout << "CPU / I/O ratio      : " << std::fixed
                      << std::setprecision(2) << doubleOf(ratio) << std::endl;
        }
        std::cout << "Utilization (1 core) : ";
        const JsonValue* utilization = at(doc, {"workload", "utilization"});
        if (utilization != nullptr) {
            std::cout << pct(doubleOf(utilization)) << std::endl;
        } else {
            std::cout << "(not computable: not every task carries "
                         "real-time attributes)"
                      << std::endl;
        }
    }
    const long long coreCount = coreCountOf(doc);
    std::cout << "Task count          : "
              << intOf(at(doc, {"workload", "task_count"})) << std::endl;
    std::cout << "Core count          : " << coreCount << std::endl;
    std::cout << "Multicore           : "
              << (coreCount > 1
                      ? "MULTICORE (" + std::to_string(coreCount) + " cores)"
                      : "SINGLE CORE")
              << std::endl;
    std::cout << "Type                : " << workloadTypeLabel(doc, tasks)
              << std::endl;
    std::cout << "Per-task attributes (arrival/deadline/period/CPU/I/O) are "
                 "shown in section 2 (WORKLOAD)."
              << std::endl;
}

void renderAnalysis(const JsonValue& doc) {
    std::cout << std::endl;
    std::cout << ctl::term::section(5, "SCHEDULER ANALYSIS") << std::endl;
    std::cout << "Results below are produced by the engine schedulability "
                 "analysers."
              << std::endl;

    const JsonValue* analysis = at(doc, {"analysis"});
    for (const char* name : {"edf", "rm"}) {
        const JsonValue* candidate =
            analysis != nullptr ? at(*analysis, {name}) : nullptr;
        std::cout << std::endl;
        std::string display = name;
        std::transform(display.begin(), display.end(), display.begin(),
                       [](unsigned char c) {
                           return static_cast<char>(std::toupper(c));
                       });
        if (candidate == nullptr) {
            std::cout << display << std::endl;
            printNotAvailableEngine("a " + display + " analysis row",
                                    "record a run that includes analysis");
            continue;
        }
        std::cout << display << std::endl;
        std::cout << "  Result      : "
                  << stringOf(at(*candidate, {"status"}),
                              "NOT_RECORDED")
                  << std::endl;
        std::cout << "  Utilization : "
                  << pct(doubleOf(at(*candidate, {"utilization"})))
                  << std::endl;
        const JsonValue* bound = at(*candidate, {"bound"});
        if (bound != nullptr) {
            std::cout << "  Bound       : "
                      << pct(doubleOf(bound)) << std::endl;
        }
        const std::string reason = stringOf(at(*candidate, {"reason"}));
        if (!reason.empty()) {
            std::cout << "  Reason      : " << reason << std::endl;
        }
    }

    std::cout << std::endl;
    const JsonValue* gedf =
        analysis != nullptr ? at(*analysis, {"gedf"}) : nullptr;
    std::cout << "G-EDF (global EDF, " << coreCountOf(doc) << " core(s))"
              << std::endl;
    if (gedf == nullptr) {
        printNotAvailableEngine(
            "a G-EDF analysis",
            "run 'ahsctl scheduler analyze' (or record with scheduler "
            "G-EDF)");
    } else {
        std::cout << "  Result      : "
                  << stringOf(at(*gedf, {"status"})) << std::endl;
        std::cout << "  Utilization : "
                  << pct(doubleOf(at(*gedf, {"utilization"}))) << std::endl;
        const JsonValue* bound = at(*gedf, {"bound"});
        if (bound != nullptr) {
            std::cout << "  Bound       : " << pct(doubleOf(bound))
                      << std::endl;
        }
        const JsonValue* maxUtil =
            at(doc, {"analysis", "gedf_max_utilization"});
        if (maxUtil != nullptr) {
            std::cout << "  Max Per-CPU : "
                      << pct(doubleOf(maxUtil)) << std::endl;
        }
        const std::string reason = stringOf(at(*gedf, {"reason"}));
        if (!reason.empty()) {
            std::cout << "  Reason      : " << reason << std::endl;
        }
    }
}

void renderEngineExecution(const JsonValue& doc) {
    std::cout << std::endl;
    std::cout << ctl::term::section(5, "ENGINE EXECUTION") << std::endl;
    const JsonValue* exec = execution(doc);
    const bool skipped =
        exec == nullptr || boolOf(at(*exec, {"skipped"}));

    std::cout << "Engine           : AHS-RTOS (batch simulation engine; no "
                 "live RUNNING window)"
              << std::endl;
    std::cout << "Execution        : "
              << (skipped ? "SKIPPED" : "COMPLETE (recorded)") << std::endl;
    if (skipped && exec != nullptr) {
        std::cout << "Skipped reason   : "
                  << stringOf(at(*exec, {"reason"}), "-") << std::endl;
    }
    std::cout << "Experiment       : "
              << stringOf(at(doc, {"experiment_id"}), "-") << " ("
              << stringOf(at(doc, {"experiment_name"}), "unnamed")
              << ")" << std::endl;
    std::cout << "Determinism      : identical inputs -> identical outputs; "
                 "the engine never samples randomly"
              << std::endl;
    std::cout << "Tasks submitted  : "
              << intOf(at(doc, {"workload", "task_count"})) << std::endl;

    if (skipped) {
        std::cout << "Details          : no engine execution was recorded"
                  << std::endl;
        return;
    }

    const JsonValue* totals = exec != nullptr ? at(*exec, {"totals"}) : nullptr;
    const JsonValue* queue = exec != nullptr ? at(*exec, {"queue"}) : nullptr;
    const JsonValue* events = recordedEvents(doc);
    std::cout << "Completed        : "
              << (exec != nullptr && at(*exec, {"completions"}) != nullptr
                      ? static_cast<long long>(
                            at(*exec, {"completions"})->size())
                      : 0)
              << " of " << intOf(at(doc, {"workload", "task_count"}))
              << std::endl;
    std::cout << "All completed    : "
              << (exec != nullptr && boolOf(at(*exec, {"all_completed"}))
                      ? "YES"
                      : "NO")
              << std::endl;
    std::cout << "Simulation time  : t=0 .. t="
              << (exec != nullptr ? intOf(at(*exec, {"total_time"})) : 0)
              << std::endl;
    std::cout << "CPU busy / idle  : "
              << (exec != nullptr ? intOf(at(*exec, {"cpu_busy_time"})) : 0)
              << " / "
              << (exec != nullptr ? intOf(at(*exec, {"cpu_idle_time"})) : 0)
              << std::endl;
    std::cout << "Capacity util    : "
              << pct(exec != nullptr
                         ? doubleOf(at(*exec, {"capacity_utilization"}))
                         : 0.0)
              << std::endl;
    if (totals != nullptr) {
        std::cout << "Context switches : "
                  << intOf(at(*totals, {"context_switches"})) << std::endl;
        std::cout << "Preemptions      : "
                  << intOf(at(*totals, {"preemptions"})) << std::endl;
        std::cout << "Migrations       : "
                  << intOf(at(*totals, {"migrations"})) << std::endl;
        std::cout << "Work steals      : "
                  << intOf(at(*totals, {"steals"})) << std::endl;
    }
    if (queue != nullptr) {
        std::cout << "Ready queue      : "
                  << stringOf(at(*queue, {"mode"})) << " mode"
                  << " (max_ready="
                  << intOf(at(*queue, {"max_ready"})) << ", enqueues="
                  << intOf(at(*queue, {"successful_enqueues"})) << ")"
                  << std::endl;
    }
    std::cout << "Event stream     : "
              << (events != nullptr
                      ? static_cast<long long>(events->size())
                      : 0)
              << " recorded engine events" << std::endl;
}

void renderDecision(const JsonValue& doc) {
    std::cout << std::endl;
    std::cout << ctl::term::section(7, "FINAL SCHEDULER DECISION") << std::endl;
    std::cout << "Recorded documents are execution results; the scheduler "
                 "decision is a"
              << std::endl;
    std::cout << "recommendation produced by the engine's adaptive analysis "
                 "- NOT an"
              << std::endl;
    std::cout << "automatic selection (no engine mode claims to auto-select "
                 "runtime)."
              << std::endl;
    const JsonValue* recommendation = at(doc, {"adaptive", "recommendation"});
    if (recommendation != nullptr &&
        !stringOf(at(*recommendation, {"scheduler"})).empty()) {
        std::cout << std::endl;
        std::cout << "REASONING (engine adaptive analysis)" << std::endl;
        std::cout << "Recommended : "
                  << stringOf(at(*recommendation, {"scheduler"})) << std::endl;
        std::cout << "RT safe     : "
                  << (boolOf(at(*recommendation, {"real_time_safe"}))
                          ? "YES"
                          : "NO")
                  << std::endl;
        std::cout << "Reason      : "
                  << stringOf(at(*recommendation, {"reason"})) << std::endl;
    } else {
        std::cout << std::endl;
        printNotAvailableEngine(
            "an adaptive scheduling recommendation",
            "run 'ahsctl scheduler analyze' or record with scheduler "
            "'adaptive'");
    }
}

void renderReadyQueue(const JsonValue& doc,
                      const std::vector<TaskInfo>& tasks) {
    std::cout << std::endl;
    std::cout << ctl::term::section(6, "READY QUEUE") << std::endl;
    const JsonValue* exec = execution(doc);
    if (exec == nullptr || boolOf(at(*exec, {"skipped"}))) {
        printNotAvailableEngine("a ready-queue view", "execute a workload "
                                 "first");
        return;
    }
    const JsonValue* queue = at(*exec, {"queue"});
    const std::string mode =
        queue != nullptr ? stringOf(at(*queue, {"mode"})) : "global";
    std::cout << "Mode  : "
              << (mode == "global"
                      ? "GLOBAL (one shared ready queue)"
                      : mode == "per_core"
                            ? "PER-CORE (each core has its own queue)"
                            : "SINGLE (single-core queue)")
              << std::endl;
    if (queue != nullptr) {
        std::cout << "Recorded queue stats: max_ready="
                  << intOf(at(*queue, {"max_ready"}))
                  << "  successful_enqueues="
                  << intOf(at(*queue, {"successful_enqueues"})) << std::endl;
    }
    std::cout << "The engine records queue statistics and membership "
                 "transitions (ARRIVED,"
              << std::endl;
    std::cout << "CPU, IO, PREEMPTED, COMPLETED) but not queue membership "
                 "snapshots."
              << std::endl;
    std::cout << "Snapshots below are reconstructed deterministically from "
                 "the recorded"
              << std::endl;
    std::cout << "event stream. Presentation order: ascending deadline "
                 "(global EDF policy)."
              << std::endl;

    const std::map<long long, long long> deadlines = deadlinesOf(tasks);
    std::vector<QueueSnapshot> snapshots = readySnapshots(doc, deadlines);
    if (snapshots.empty()) {
        std::cout << std::endl;
        std::cout << "(no queue-affecting events recorded)" << std::endl;
        return;
    }
    std::cout << std::endl;
    for (const QueueSnapshot& snapshot : snapshots) {
        std::cout << "Snapshot t=" << snapshot.t << "  (" << snapshot.trigger
                  << ")" << std::endl;
        std::cout << "  " << readyChain(snapshot.ready) << std::endl;
    }
    std::cout << std::endl;
    std::cout << "These snapshots are INFERRED FROM RECORDED EXECUTION - the "
                 "engine does not"
              << std::endl;
    std::cout << "record queue order or membership directly." << std::endl;
}

void renderCoreStatus(const JsonValue& doc, const DerivedExecution& derived) {
    std::cout << std::endl;
    std::cout << ctl::term::section(7, "CORE STATUS") << std::endl;
    const JsonValue* exec = execution(doc);
    if (exec == nullptr || boolOf(at(*exec, {"skipped"}))) {
        printNotAvailableEngine("per-core activity", "execute a workload "
                                 "first");
        return;
    }
    std::cout << "SIMULATED ENGINE CPU ACTIVITY (engine busy/idle times - "
                 "NOT host CPU usage)"
              << std::endl;
    const JsonValue* perCore = at(*exec, {"per_core"});
    if (perCore == nullptr || !perCore->isArray()) {
        std::cout << "(no per-core metrics in the recorded document)"
                  << std::endl;
        return;
    }

    const std::size_t cores = derived.coreBusy.size();
    for (std::size_t c = 0; c < cores && c < perCore->asArray()->size(); ++c) {
        const JsonValue& core = (*perCore->asArray())[c];
        const long long busy = intOf(at(core, {"busy"}));
        const long long idle = intOf(at(core, {"idle"}));
        const double utilization = doubleOf(at(core, {"utilization"}));
        const long long total = busy + idle;

        std::cout << std::endl;
        if (c < derived.endRunTask.size() && derived.endRunTask[c] >= 0) {
            std::cout << "Core " << c << " : RUNNING "
                      << taskLabel(derived.endRunTask[c]) << " (since t="
                      << derived.endRunStart[c] << ")" << std::endl;
        } else if (total > 0 && busy == 0) {
            std::cout << "Core " << c << " : IDLE" << std::endl;
        } else {
            std::cout << "Core " << c << " : IDLE (at end of simulation)"
                      << std::endl;
        }
        std::cout << "        " << ctl::term::bar16(utilization) << "  busy "
                  << pct(utilization) << "  (busy=" << busy
                  << " idle=" << idle << ")" << std::endl;
        std::cout << "        distinct tasks=" << intOf(at(core, {"tasks"}))
                  << "  switches="
                  << intOf(at(core, {"context_switches"}))
                  << "  preemptions=" << intOf(at(core, {"preemptions"}))
                  << "  migrations=" << intOf(at(core, {"migrations"}))
                  << "  steals=" << intOf(at(core, {"steals"})) << std::endl;

        // Idle -> work sequences derived from recorded bursts.
        if (c < derived.coreBusy.size()) {
            std::vector<std::pair<long long, long long>> gaps;
            long long cursor = 0;
            for (const Burst& burst : derived.coreBusy[c]) {
                if (burst.start > cursor) {
                    gaps.push_back({cursor, burst.start});
                }
                cursor = std::max(cursor, burst.end);
            }
            const long long totalTime =
                exec != nullptr ? intOf(at(*exec, {"total_time"})) : 0;
            if (cursor < totalTime) {
                gaps.push_back({cursor, totalTime});
            }
            if (!gaps.empty()) {
                std::cout << "        IDLE INTERVALS (derived from recorded CPU spans):"
                          << std::endl;
                std::size_t shown = 0;
                for (const auto& gap : gaps) {
                    if (shown >= 4) {
                        std::cout << "          ..." << std::endl;
                        break;
                    }
                    std::string nextTask = "(no subsequent CPU event recorded)";
                    for (const Burst& candidate : derived.coreBusy[c]) {
                        if (candidate.start >= gap.second) {
                            nextTask = taskLabel(candidate.task);
                            break;
                        }
                    }
                    std::cout << "          IDLE [" << gap.first << ","
                              << gap.second << ")";
                    if (nextTask != "(no subsequent CPU event recorded)") {
                        std::cout << "  ->  " << nextTask;
                    }
                    std::cout << std::endl;
                    ++shown;
                }
            }
        }
    }
    std::cout << std::endl;
    std::cout << "Idle cores are reported here with their real busy/idle "
                 "times; a core marked"
              << std::endl;
    std::cout << "IDLE received no work (or was idle between bursts) and "
                 "that idle time is"
              << std::endl;
    std::cout << "part of the authoritative per-core accounting above."
              << std::endl;
}

void renderCpuIoActivity(const std::vector<TaskInfo>& tasks,
                          const DerivedExecution& derived) {
    std::cout << std::endl;
    std::cout << ctl::term::section(9, "CPU / I/O EXECUTION") << std::endl;
    std::cout << "Primary view : authoritative execution trace reconstructed deterministically" << std::endl;
    std::cout << "CPU spans    : RECORDED ENGINE EVENTS (CPU)" << std::endl;
    std::cout << "I/O waits    : RECORDED ENGINE EVENTS (IO -> IO_COMPLETED)" << std::endl;
    std::cout << std::endl;
    for (const TaskInfo& task : tasks) {
        const auto cpuFound = derived.taskCpu.find(task.id);
        const auto ioFound = derived.taskIo.find(task.id);
        const std::vector<Burst>& cpuBursts =
            cpuFound != derived.taskCpu.end() ? cpuFound->second : kEmptyBursts;
        const std::vector<IoWait>& ioWaits =
            ioFound != derived.taskIo.end() ? ioFound->second : kEmptyIoWaits;
        std::cout << taskLabel(task.id) << std::endl;
        std::cout << "  CPU : ";
        if (cpuBursts.empty()) {
            std::cout << "NOT RECORDED";
        } else {
            for (std::size_t i = 0; i < cpuBursts.size(); ++i) {
                if (i != 0) std::cout << " -> ";
                const Burst& burst = cpuBursts[i];
                std::cout << "Core " << burst.core << " [" << burst.start << "," << burst.end << ")";
            }
        }
        std::cout << std::endl;
        std::cout << "  I/O : ";
        if (ioWaits.empty()) {
            std::cout << "NONE RECORDED";
        } else {
            for (std::size_t i = 0; i < ioWaits.size(); ++i) {
                if (i != 0) std::cout << " -> ";
                const IoWait& wait = ioWaits[i];
                std::cout << "[" << wait.start << "," << wait.end << ")";
            }
        }
        std::cout << std::endl;
        std::cout << "  Defined phases : " << phasePlanText(task) << std::endl;
    }
    std::cout << std::endl;
    std::cout << "Interpretation:" << std::endl;
    std::cout << "  CPU/I/O execution above comes from the engine event stream." << std::endl;
    std::cout << "  Defined phases describe the submitted workload only." << std::endl;
    std::cout << "  The terminal does not invent execution from the phase plan." << std::endl;
}
void renderMigration(const JsonValue& doc) {
    std::cout << std::endl;
    std::cout << ctl::term::section(10, "MIGRATION") << std::endl;
    const JsonValue* events = recordedEvents(doc);
    if (events == nullptr) {
        printNotAvailableEngine("migration events", "execute a workload "
                                "first");
        return;
    }

    std::vector<const JsonValue*> migrations;
    for (const JsonValue& event : *events->asArray()) {
        if (stringOf(at(event, {"type"})) == "MIGRATED") {
            migrations.push_back(&event);
        }
    }

    std::cout << "MIGRATION (recorded events)" << std::endl;
    if (migrations.empty()) {
        std::cout << "  No MIGRATED event was recorded by the engine in "
                     "this execution."
                  << std::endl;
    } else {
        for (const JsonValue* event : migrations) {
            const long long task = intOf(at(*event, {"task"}), -1);
            const long long core = intOf(at(*event, {"core"}), -1);
            const long long target = intOf(at(*event, {"target_core"}), -1);
            if (task < 0 || core < 0 || target < 0) {
                continue;
            }
            std::cout << "  " << taskLabel(task) << " : Core " << core << " ";
            for (int i = 0; i < 10; ++i) {
                std::cout << kArrow;
            }
            std::cout << kArrowHead << " Core " << target << "   at T="
                      << intOf(at(*event, {"time"})) << std::endl;
            std::cout << "      (cross-core reassignment - the task was "
                         "dispatched to a"
                      << std::endl;
            std::cout << "       different core than the one it last ran on;"
                         " the engine records"
                      << std::endl;
            std::cout << "       no textual reason per event)" << std::endl;
        }
    }
}

void renderWorkStealing(const JsonValue& doc) {
    std::cout << std::endl;
    std::cout << ctl::term::section(11, "WORK STEALING") << std::endl;
    const JsonValue* events = recordedEvents(doc);
    if (events == nullptr) {
        printNotAvailableEngine("work-stealing events", "execute a workload "
                                "first");
        return;
    }

    std::vector<const JsonValue*> steals;
    for (const JsonValue& event : *events->asArray()) {
        if (stringOf(at(event, {"type"})) == "STOLEN") {
            steals.push_back(&event);
        }
    }

    std::cout << "WORK STEALING (recorded events)" << std::endl;
    if (steals.empty()) {
        std::cout << "  No STOLEN event was recorded by the engine in this "
                     "execution."
                  << std::endl;
    } else {
        for (const JsonValue* event : steals) {
            const long long task = intOf(at(*event, {"task"}), -1);
            const long long core = intOf(at(*event, {"core"}), -1);
            const long long target = intOf(at(*event, {"target_core"}), -1);
            if (task < 0 || core < 0 || target < 0) {
                continue;
            }
            std::cout << "  " << taskLabel(task) << " : Core " << core
                      << " (victim) ";
            for (int i = 0; i < 10; ++i) {
                std::cout << kArrow;
            }
            std::cout << kArrowHead << " Core " << target
                      << " (stealer)   at T="
                      << intOf(at(*event, {"time"})) << std::endl;
            std::cout << "      (a free core took a READY task from the most "
                         "loaded core's"
                      << std::endl;
            std::cout << "       queue - real queue transfer recorded by the "
                         "engine)" << std::endl;
        }
    }
}

void renderTaskLifecycle(const JsonValue& doc,
                         const std::vector<TaskInfo>& tasks,
                         const DerivedExecution& derived) {
    std::cout << std::endl;
    std::cout << ctl::term::section(11, "TASK LIFECYCLE") << std::endl;
    std::cout << "Five-state execution model (CONCEPTUAL):" << std::endl;
    std::cout << "  CREATED/NEW -> READY -> RUNNING -> BLOCKED(IO) -> READY"
              << std::endl;
    std::cout << "                                      +-> COMPLETED"
              << std::endl;
    std::cout << "  READY is reconstructed only where the recorded event stream "
                 "supports it."
              << std::endl;
    std::cout << "  BLOCKED/IO_WAIT represents the interval between recorded "
                 "IO and IO_COMPLETED events."
              << std::endl;
    std::cout << "Annotation: ARRIVED / CPU (RUNNING) / IO (IO_WAIT) / "
                 "PREEMPTED / MIGRATED"
              << std::endl;
    std::cout << "            / STOLEN / COMPLETED are RECORDED engine "
                 "events. READY is a"
              << std::endl;
    std::cout << "            conceptual state INFERRED between an "
                 "ARRIVED/IO_COMPLETED/"
              << std::endl;
    std::cout << "            PREEMPTED event and the task's next CPU event."
              << std::endl;

    const JsonValue* events = recordedEvents(doc);
    if (events == nullptr) {
        printNotAvailableEngine("per-task event chains", "execute a workload "
                                 "first");
        return;
    }
    const JsonValue* exec = execution(doc);
    const JsonValue* completions =
        exec != nullptr ? at(*exec, {"completions"}) : nullptr;

    std::map<long long, long long> completionOf;
    if (completions != nullptr) {
        for (const std::string& key : completions->keys()) {
            completionOf[std::stoll(key)] = intOf(completions->find(key));
        }
    }

    for (const TaskInfo& task : tasks) {
        std::cout << std::endl;
        std::cout << taskLabel(task.id) << "  (deadline "
                  << task.deadline << ", completion ";
        const auto completion = completionOf.find(task.id);
        if (completion != completionOf.end()) {
            std::cout << completion->second;
        } else {
            std::cout << "not completed";
        }
        std::cout << ")" << std::endl;

        std::cout << std::left << std::setw(8) << "t"
                  << std::setw(16) << "event"
                  << std::setw(28) << "placement"
                  << "annotation" << std::endl;

        for (const JsonValue& event : *events->asArray()) {
            const long long eventTask = intOf(at(event, {"task"}), -1);
            if (eventTask != task.id) {
                continue;
            }
            const std::string type = stringOf(at(event, {"type"}));
            const long long time = intOf(at(event, {"time"}));

            std::string placement;
            const long long core = intOf(at(event, {"core"}), -1);
            const long long target = intOf(at(event, {"target_core"}), -1);
            if (core >= 0 && target >= 0) {
                placement = "Core " + std::to_string(core) + " -> Core " +
                            std::to_string(target);
            } else if (core >= 0) {
                placement = "Core " + std::to_string(core);
            }

            std::string annotation;
            if (type == "ARRIVED") {
                annotation = "READY (entry, inferred)";
            } else if (type == "CPU") {
                annotation = "RUNNING (recorded)";
            } else if (type == "CPU_COMPLETED") {
                annotation = "CPU burst ended (recorded)";
            } else if (type == "IO") {
                annotation = "IO_WAIT (recorded)";
            } else if (type == "IO_COMPLETED") {
                annotation = "READY (inferred)";
            } else if (type == "COMPLETED") {
                annotation = "DONE (recorded)";
            } else if (type == "PREEMPTED") {
                annotation = "READY (re-entered, inferred)";
            } else if (type == "MIGRATED") {
                annotation = "core reassigned (recorded)";
            } else if (type == "STOLEN") {
                annotation = "READY (re-entered, inferred)";
            }

            std::cout << std::left << std::setw(8) << time
                      << std::setw(16) << eventTypeName(type)
                      << std::setw(28) << placement
                      << annotation << std::endl;
        }
    }
}

void renderDeadlines(const JsonValue& doc) {
    std::cout << std::endl;
    std::cout << ctl::term::section(12, "DEADLINES") << std::endl;
    const JsonValue* exec = execution(doc);
    if (exec == nullptr || boolOf(at(*exec, {"skipped"}))) {
        printNotAvailableEngine("per-task deadline results",
                                "execute a workload first");
        return;
    }
    const JsonValue* deadlines = at(*exec, {"deadlines"});
    if (deadlines == nullptr || !deadlines->isObject()) {
        printNotAvailableEngine("a deadline analysis", "");
        return;
    }
    const JsonValue* rows = at(*deadlines, {"tasks"});
    std::cout << std::left << std::setw(8) << "Task"
              << std::setw(12) << "Deadline"
              << std::setw(14) << "Completion"
              << "Result" << std::endl;
    if (rows != nullptr && rows->isArray()) {
        for (const JsonValue& row : *rows->asArray()) {
            const long long task = intOf(at(row, {"task_id"}), -1);
            const long long deadline = intOf(at(row, {"deadline"}));
            const JsonValue* completion = at(row, {"completion"});
            std::cout << std::left << std::setw(8) << taskLabel(task)
                      << std::setw(12) << deadline;
            if (completion != nullptr) {
                std::cout << std::setw(14) << intOf(completion);
            } else {
                std::cout << std::setw(14) << "(not completed)";
            }
            std::cout << (boolOf(at(row, {"met"})) ? "MET" : "MISSED")
                      << std::endl;
        }
    }
    std::cout << std::endl;
    std::cout << "All deadlines met : "
              << (boolOf(at(*deadlines, {"all_met"})) ? "YES" : "NO")
              << std::endl;
    std::cout << "Met               : "
              << intOf(at(*deadlines, {"met_count"})) << " of "
              << intOf(at(*deadlines, {"met_count"})) +
                     intOf(at(*deadlines, {"missed"})) << std::endl;
    std::cout << "Missed            : "
              << intOf(at(*deadlines, {"missed"})) << std::endl;
    const JsonValue* feasibility = at(doc, {"feasibility"});
    if (feasibility != nullptr) {
        std::cout << "Feasibility      : "
                  << stringOf(at(*feasibility, {"verdict"}), "-") << std::endl;
    }
}

void renderPerformance(const JsonValue& doc) {
    std::cout << std::endl;
    std::cout << ctl::term::section(13, "PERFORMANCE") << std::endl;
    const JsonValue* exec = execution(doc);
    if (exec == nullptr || boolOf(at(*exec, {"skipped"}))) {
        printNotAvailableEngine("performance metrics", "execute a workload "
                                 "first");
        return;
    }
    const long long total = intOf(at(*exec, {"total_time"}));
    const long long busy = intOf(at(*exec, {"cpu_busy_time"}));
    const long long idle = intOf(at(*exec, {"cpu_idle_time"}));
    const double capacity = doubleOf(at(*exec, {"capacity_utilization"}));
    const JsonValue* totals = at(*exec, {"totals"});
    const JsonValue* completions = at(*exec, {"completions"});
    const JsonValue* queue = at(*exec, {"queue"});

    std::cout << "Total simulation time : " << total << std::endl;
    std::cout << "CPU busy time         : " << busy << std::endl;
    std::cout << "CPU idle time         : " << idle << std::endl;
    std::cout << "Capacity utilization  : " << pct(capacity)
              << "   (AHS-RTOS SIMULATION UTILIZATION = busy/(busy+idle) "
                 "across"
              << std::endl;
    std::cout << "                         all cores - NOT host CPU usage)"
              << std::endl;
    if (totals != nullptr) {
        std::cout << "Context switches      : "
                  << intOf(at(*totals, {"context_switches"})) << std::endl;
        std::cout << "Preemptions           : "
                  << intOf(at(*totals, {"preemptions"})) << std::endl;
        std::cout << "Migrations            : "
                  << intOf(at(*totals, {"migrations"})) << std::endl;
        std::cout << "Work steals           : "
                  << intOf(at(*totals, {"steals"})) << std::endl;
    }
    const long long completedCount =
        completions != nullptr
            ? static_cast<long long>(completions->size())
            : 0;
    std::cout << "Tasks completed       : " << completedCount << " of "
              << intOf(at(doc, {"workload", "task_count"})) << std::endl;
    std::cout << "All tasks completed   : "
              << (boolOf(at(*exec, {"all_completed"})) ? "YES" : "NO")
              << std::endl;
    if (queue != nullptr) {
        std::cout << "Ready queue ("
                  << stringOf(at(*queue, {"mode"})) << ")   : max_ready="
                  << intOf(at(*queue, {"max_ready"}))
                  << "  enqueues="
                  << intOf(at(*queue, {"successful_enqueues"})) << std::endl;
    }
}

void renderComparison(const std::vector<ComparisonRow>& rows) {
    std::cout << std::endl;
    std::cout << ctl::term::section(6, "SCHEDULER COMPARISON") << std::endl;
    if (rows.empty()) {
        std::cout << "(no comparison was requested for this report)"
                  << std::endl;
        std::cout << "Run 'ahsctl report --compare fcfs,edf,rm,g-edf "
                     "--cores N' or"
                  << std::endl;
        std::cout << "'ahsctl compare --schedulers ...' to compare schedulers "
                     "on this workload."
                  << std::endl;
        std::cout << "Every run is a real engine execution of the staged "
                     "workload; no metric is"
                  << std::endl;
        std::cout << "estimated." << std::endl;
        return;
    }
    std::cout << "Live engine runs of the same staged workload - every row "
                 "is a complete"
              << std::endl;
    std::cout << "authoritative execution." << std::endl;
    printComparisonOutcome(rows, std::cout);
}

void renderFinalVerdict(const JsonValue& doc) {
    std::cout << std::endl;
    std::cout << ctl::term::section(16, "FINAL VERDICT") << std::endl;
    const bool skipped = executionSkipped(doc);
    const JsonValue* exec = execution(doc);
    const JsonValue* gedf = at(doc, {"analysis", "gedf"});
    const JsonValue* feasibility = at(doc, {"feasibility"});

    const long long taskCount = intOf(at(doc, {"workload", "task_count"}), 0);
    const long long completed =
        exec != nullptr && at(*exec, {"completions"}) != nullptr
            ? static_cast<long long>(at(*exec, {"completions"})->size())
            : 0;
    const long long missed =
        exec != nullptr ? intOf(at(*exec, {"deadlines", "missed"})) : 0;

    std::cout << "Feasibility (engine) : ";
    if (gedf != nullptr) {
        std::cout << stringOf(at(*gedf, {"status"}), "-") << " (G-EDF";
        const JsonValue* bound = at(*gedf, {"bound"});
        if (bound != nullptr && !skipped) {
            std::cout << ": utilization "
                      << pct(doubleOf(at(*gedf, {"utilization"})))
                      << " <= bound " << pct(doubleOf(bound));
        }
        std::cout << ")";
    } else if (feasibility != nullptr) {
        std::cout << stringOf(at(*feasibility, {"verdict"}), "-");
    } else {
        std::cout << "not recorded for this run";
    }
    std::cout << std::endl;

    std::cout << "Execution outcome    : ";
    if (skipped) {
        std::cout << "NOT EXECUTED - the engine did not run the workload";
        const JsonValue* skipReason =
            exec != nullptr ? at(*exec, {"reason"}) : nullptr;
        if (skipReason != nullptr) {
            std::cout << " (" << stringOf(skipReason) << ")";
        }
        std::cout << std::endl;
    } else {
        std::cout << completed << "/" << taskCount << " task(s) completed; "
                  << (taskCount - missed) << "/" << taskCount
                  << " deadlines met (" << missed << " missed)"
                  << std::endl;
    }

    std::cout << "Overall verdict      : ";
    if (skipped) {
        std::cout << "NOT EXECUTED" << std::endl;
    } else if (missed == 0 && completed == taskCount) {
        std::cout << "PASSED - all tasks completed and all deadlines met "
                     "within the simulation window"
                  << std::endl;
    } else if (missed == 0) {
        std::cout << "REVIEW - all deadlines met, but " << (taskCount - completed)
                  << " task(s) did not complete" << std::endl;
    } else {
        std::cout << "FAILED - " << missed << " deadline miss(es) recorded"
                  << std::endl;
    }
}

void renderRecommendation(const JsonValue& doc,
                          const std::vector<TaskInfo>& tasks) {
    std::cout << std::endl;
    std::cout << ctl::term::section(17, "RECOMMENDATION") << std::endl;
    const bool skipped = executionSkipped(doc);
    const JsonValue* exec = execution(doc);
    const JsonValue* recommendation = at(doc, {"adaptive", "recommendation"});

    std::cout << "The scheduler decision is a recommendation produced by the "
                 "engine's adaptive"
              << std::endl;
    std::cout << "analysis - NOT an automatic runtime selection (no engine "
                 "mode auto-selects)."
              << std::endl;
    std::cout << std::endl;

    if (recommendation != nullptr &&
        !stringOf(at(*recommendation, {"scheduler"})).empty()) {
        std::cout << "Recommended      : "
                  << stringOf(at(*recommendation, {"scheduler"})) << std::endl;
        std::cout << "RT safe         : "
                  << (boolOf(at(*recommendation, {"real_time_safe"}))
                          ? "YES"
                          : "NO")
                  << std::endl;
        const std::string reason = stringOf(at(*recommendation, {"reason"}));
        if (!reason.empty()) {
            std::cout << "Reason          : " << reason << std::endl;
        }
        std::cout << "Recommendation source : ENGINE (adaptive analysis)"
                  << std::endl;
    } else {
        std::cout << "Recommended      : NOT AVAILABLE FROM ENGINE" << std::endl;
        std::cout << "Recommendation source : NONE" << std::endl;
        std::cout << "Reason          : the recorded document contains no "
                     "adaptive recommendation."
                  << std::endl;
    }

    const long long taskCount = static_cast<long long>(tasks.size());
    const long long completed =
        exec != nullptr && at(*exec, {"completions"}) != nullptr
            ? static_cast<long long>(at(*exec, {"completions"})->size())
            : 0;
    const long long missed =
        exec != nullptr ? intOf(at(*exec, {"deadlines", "missed"})) : 0;
    const long long migrations =
        exec != nullptr ? intOf(at(*exec, {"totals", "migrations"})) : 0;
    const long long steals =
        exec != nullptr ? intOf(at(*exec, {"totals", "steals"})) : 0;

    std::cout << std::endl;
    std::cout << "Reason (terminal, from recorded facts):" << std::endl;
    if (skipped) {
        std::cout << "  - the engine did not execute the workload";
        const JsonValue* skipReason =
            exec != nullptr ? at(*exec, {"reason"}) : nullptr;
        if (skipReason != nullptr) {
            std::cout << " (" << stringOf(skipReason) << ")";
        }
        std::cout << std::endl;
    } else {
        std::cout << "  - " << completed << "/" << taskCount
                  << " tasks completed within the simulation window"
                  << std::endl;
        std::cout << "  - " << (taskCount - missed) << "/" << taskCount
                  << " deadlines met (" << missed << " missed)"
                  << std::endl;
        if (migrations > 0) {
            std::cout << "  - " << migrations
                      << " recorded cross-core migration(s) enabled load "
                         "balancing"
                      << std::endl;
        }
        if (steals > 0) {
            std::cout << "  - " << steals
                      << " recorded work-steal(s) kept free cores busy"
                      << std::endl;
        }
    }
}

void renderDataIntegrity() {
    std::cout << std::endl;
    std::cout << ctl::term::section(18, "DATA INTEGRITY") << std::endl;
    std::cout << "RECORDED      : values/events returned by the AHS-RTOS engine"
              << std::endl;
    std::cout << "DERIVED       : deterministic queue/timeline reconstruction"
              << std::endl;
    std::cout << "INPUT         : task definitions supplied by the operator"
              << std::endl;
    std::cout << "NOT AVAILABLE : missing engine facts are never fabricated"
              << std::endl;
    std::cout << std::endl;
    std::cout << "Every execution metric above comes from the authoritative "
                 "engine document."
              << std::endl;
    std::cout << "The terminal only organizes those facts for demonstration "
                 "and analysis."
              << std::endl;
}

void renderReport(const JsonValue& doc,
                  const std::vector<ComparisonRow>& comparisonRows) {
    const std::vector<TaskInfo> tasks = tasksOf(doc);
    const DerivedExecution derived = deriveExecution(doc, tasks);

    std::cout << ctl::term::banner(
                     "AHS-RTOS TERMINAL CONTROL CENTER - MASTER "
                     "DEMONSTRATION") << std::endl;
    std::cout << "REAL-TIME SCHEDULING / MULTICORE / WORK-STEALING "
                 "EXECUTION REPORT" << std::endl;
    std::cout << ctl::term::rule('=') << std::endl;
    std::cout << "Source : "
              << stringOf(at(doc, {"experiment_id"}), "recorded result")
              << " (authoritative engine document)" << std::endl;
    std::cout << "Flow   : manual tasks -> staged workload -> eligibility gate "
                 "-> engine analysis"
              << std::endl;
    std::cout << "       -> scheduler -> ready queue -> core execution -> I/O "
                 "-> migration -> work"
              << std::endl;
    std::cout << "       stealing -> task lifecycle -> comparison -> deadlines "
                 "-> verdict -> recommendation"
              << std::endl;
    std::cout << std::endl;

    // The eligibility gate is evaluated by the command layer before this
    // function runs; the report body is reached only when it passed.
    renderSystemStatus(doc, tasks);
    renderTaskPool(tasks);
    renderClassification(doc, tasks);
    renderAnalysis(doc);
    renderEngineExecution(doc);
    renderReadyQueue(doc, tasks);
    renderCoreStatus(doc, derived);
    std::cout << std::endl;
    std::cout << ctl::term::section(8, "EXECUTION TIMELINE") << std::endl;
    printTimeline(doc, derived, tasks);
    renderCpuIoActivity(tasks, derived);
    renderMigration(doc);
    renderWorkStealing(doc);
    renderTaskLifecycle(doc, tasks, derived);
    renderComparison(comparisonRows);
    renderDeadlines(doc);
    renderPerformance(doc);
    renderFinalVerdict(doc);
    renderRecommendation(doc, tasks);
    renderDataIntegrity();
    renderWhyAhsRtos();
}

}  // namespace report
}  // namespace ctl