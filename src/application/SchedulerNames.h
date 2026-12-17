/*
 * AHS-RTOS centralized scheduler naming.
 *
 * THE single authoritative source for the public (user-facing) scheduler
 * list and the display names used by the CLI (ahsctl), the report renderer
 * and the dashboard.  Everything that presents a scheduler to an operator
 * must resolve names through this header; there must be no separate
 * id->name tables in main.cpp, the renderer or the UI JavaScript.
 *
 * The engine accepts a wider set of identifiers for API compatibility
 * (historic phase13..phase17 aliases).  Those aliases are legal engine
 * identifiers and remain accepted, but they are never advertised as
 * distinct user-facing schedulers and never leak into operator output as
 * "phaseNN" labels.
 */

#ifndef AHS_APPLICATION_SCHEDULER_NAMES_H_
#define AHS_APPLICATION_SCHEDULER_NAMES_H_

#include <string>
#include <utility>
#include <vector>

namespace ahs {
namespace app {

// Public scheduler grant id.  Every entry is an identifier the engine
// accepts; `gedf` is the public spelling of the global-EDF scheduler that
// is stored/wired internally as the phase17 engine identifier.
struct SchedulerDescriptor {
    std::string id;
    std::string name;
};

// The user-facing scheduler set (display order).  This is what operators
// type, what the dashboard offers, and what example text advertises.
inline const std::vector<SchedulerDescriptor>& publicSchedulers() {
    static const std::vector<SchedulerDescriptor> kPublic = {
        {"fcfs", "FCFS"},
        {"sjf", "SJF"},
        {"priority", "Priority"},
        {"rr", "Round Robin"},
        {"rr4", "Round Robin (Q=4)"},
        {"edf", "EDF"},
        {"rm", "Rate Monotonic"},
        {"gedf", "G-EDF"},
    };
    return kPublic;
}

// Implemented application modes with dedicated analysis or queue behavior.
inline const std::vector<SchedulerDescriptor>& advancedSchedulers() {
    static const std::vector<SchedulerDescriptor> modes = {
        {"adaptive", "Adaptive"},
        {"dqrr", "Dynamic Quantum Round Robin"},
        {"hybrid", "Hybrid"},
        {"balanced-hybrid", "Hybrid (Balanced)"},
        {"lowestid", "Lowest task ID"},
    };
    return modes;
}

inline std::vector<SchedulerDescriptor> comparisonSchedulers() {
    auto catalog = publicSchedulers();
    catalog.insert(catalog.end(), advancedSchedulers().begin(), advancedSchedulers().end());
    return catalog;
}

// Display name for any identifier the engine accepts (including the
// legacy phaseNN aliases).  Unrecognised identifiers pass through
// unchanged so an unknown value is visible instead of silently relabelled.
inline std::string schedulerDisplayName(const std::string& identifier) {
    for (const SchedulerDescriptor& entry : publicSchedulers()) {
        if (entry.id == identifier) {
            return entry.name;
        }
    }
    for (const auto& entry : advancedSchedulers()) {
        if (entry.id == identifier) {
            return entry.name;
        }
    }
    if (identifier == "phase13" || identifier == "phase14") {
        return "Hybrid";
    }
    if (identifier == "phase15") {
        return "Hybrid (Balanced)";
    }
    if (identifier == "phase16" || identifier == "phase17") {
        return "G-EDF";
    }
    if (identifier == "gedf" || identifier == "g-edf" ||
        identifier == "global-edf") {
        return "G-EDF";
    }
    return identifier;
}

// Maps any operator-facing spelling of a scheduler onto the identifier the
// engine accepts for POST /experiments.  The public "gedf" spelling maps to
// the engine's global-EDF id (phase17); historic phaseNN ids are preserved.
inline std::string apiSchedulerId(const std::string& identifier) {
    if (identifier == "gedf" || identifier == "g-edf" ||
        identifier == "global-edf") {
        return "phase17";
    }
    if (identifier == "phase16") {
        return "phase17";
    }
    return identifier;
}

// Whether the identifier denotes the global EDF scheduler in any spelling.
inline bool isGlobalEdf(const std::string& identifier) {
    return identifier == "gedf" || identifier == "g-edf" ||
           identifier == "global-edf" || identifier == "phase16" ||
           identifier == "phase17";
}

// Canonical public identifiers for benchmark grouping and saved cell lookup.
inline std::string benchmarkSchedulerId(const std::string& identifier) {
    if (identifier == "phase13" || identifier == "phase14") return "hybrid";
    if (identifier == "phase15") return "balanced-hybrid";
    if (isGlobalEdf(identifier)) return "gedf";
    return identifier;
}

}  // namespace app
}  // namespace ahs

#endif  // AHS_APPLICATION_SCHEDULER_NAMES_H_
