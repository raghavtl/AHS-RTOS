#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "../core/Task.h"

namespace ahs {
namespace app {

/*
 * Phase 19 explicit experiment request model.
 *
 * A request is fully self-contained: workload definition, scheduler
 * selection, core configuration, optional per-scheduler settings, and
 * optional metadata. No global or environment state participates in the
 * experiment semantics.
 */

// One phase of one task, using the existing engine PhaseType.
struct PhaseSpec {
    PhaseType type = PhaseType::CPU;
    int duration = 0;
};

// Boundary task definition. Converted to the engine Task model by the
// WorkloadAdapter at the Phase 19 boundary; the engine Task is never
// exposed to callers.
struct TaskSpec {
    int id = 0;
    int arrival = 0;
    int priority = 0;
    int deadline = 0;
    int period = 0;
    int wcet = 0;
    std::vector<PhaseSpec> phases;
    TaskCriticality criticality = TaskCriticality::UNSPECIFIED;
};

// Workload input: a `.txt` workload file OR an inline task listing. When
// neither file nor tasks are supplied, the workload is explicitly empty and
// is never substituted with the default workload.
struct WorkloadSpec {
    std::optional<std::string> file;
    std::vector<TaskSpec> tasks;
};

struct ExperimentRequest {
    WorkloadSpec workload;

    // One of the supported scheduler identifiers:
    //   fcfs, sjf, priority, rr, rr4, edf, rm
    // Compatibility-only engine identifiers remain accepted by the engine.
    std::string scheduler;

    // Number of simulated cores, 1..kMaxSimulatedCores (64).
    std::size_t coreCount = 1;

    // Optional Round-Robin quantum override. Only valid together with the
    // "rr" scheduler; without an override the project conventions apply
    // (rr = 2, rr4 = 4).
    std::optional<int> roundRobinQuantum;

    // Optional caller metadata; does not influence execution.
    std::string experimentName;
    std::string description;
    std::map<std::string, std::string> metadata;

    // Phase 24: optional reproducibility seed/repetition.
    // If present, they are recorded in the canonical config and manifest
    // but do not otherwise alter deterministic execution of explicit tasks.
    // For generated workloads, the seed determines the workload bytes.
    std::optional<int> seed;
    std::optional<int> repetition;
};

} // namespace app
} // namespace ahs