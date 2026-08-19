#ifndef AHS_RTOS_EXPERIMENT_JSON_RESULT_WRITER_H
#define AHS_RTOS_EXPERIMENT_JSON_RESULT_WRITER_H

#include "../adaptive/SchedulingRecommendation.h"
#include "../classification/WorkloadClassification.h"
#include "../execution/ExecutionResult.h"
#include "../realtime/RealtimeTypes.h"
#include "../scheduler/HybridSchedulerTypes.h"
#include "../workload/Workload.h"

#include <iosfwd>
#include <optional>
#include <string>

namespace ahs {
namespace experiment {

/*
 * Phase 18 machine-readable experiment results.
 *
 * The AHS-RTOS CLI emits human-readable results for interactive use. Phase
 * 18 adds a stable, deterministic, backward-compatible JSON document for the
 * experiment framework: the `--json` CLI flag produces exactly one JSON
 * object on stdout containing the workload definition, the actual
 * ExecutionResult produced by the real engine, the deadline analysis, the
 * schedulability analysis, and (where applicable) the hybrid/adaptive
 * decision. No timestamps or other non-deterministic fields are emitted, so
 * identical experiments produce byte-identical documents.
 *
 * The JSON layer only SERIALIZES results produced by the existing engine and
 * analyzers; it never computes scheduling decisions itself.
 */

// Engine configuration of one experiment run. `mode` names the CLI mode the
// experiment replicates; `scheduler` is the actual scheduler that ran.
struct JsonRunConfig {
    std::string mode;          // e.g. "scheduler", "hybrid", "phase13"...
    std::string scheduler;     // e.g. "edf", "rr", "hybrid", "gedf"
    std::size_t coreCount = 1;
    long long quantum = 0;     // 0 when the scheduler has no quantum
};

// Everything the writer needs beyond the workload and the ExecutionResult.
struct JsonExperimentData {
    JsonRunConfig run;

    // Experiment correlation (API session only): stable "EXP-###" identity
    // assigned by the hosting API so the terminal and the dashboard can
    // reference the same authoritative execution. The engine itself has no
    // identity concept, so the standalone CLI never sets this field and the
    // emitted document stays byte-identical to previous phases.
    std::string experimentId;

    // Workload provenance: file path or "generated" for synthetic workloads.
    std::string workloadSource;

    // Hybrid-based modes (hybrid, multicore, phase13..phase15): the real
    // HybridScheduler decision and profile of the SAME configuration.
    bool hybridValid = false;
    std::optional<WorkloadProfile> profile;
    std::optional<HybridDecision> decision;
    std::string hybridError;

    // Adaptive mode: the real classifier and recommendation.
    std::optional<WorkloadClassification> classification;
    std::optional<SchedulingRecommendation> recommendation;

    // Schedulability analysis (always present): actual EDF/RM verdicts and,
    // for phase17, the G-EDF multiprocessor verdict.
    AnalysisResult edfAnalysis;
    AnalysisResult rmAnalysis;
    std::optional<AnalysisResult> gedfAnalysis;
    // Phase 17: maximum per-task utilization u_max (computed by the CLI with
    // the UtilizationAnalyzer, exactly like the phase 17 output).
    std::optional<double> gedfMaxUtilization;

    // When execution was skipped by the actual mode semantics (e.g. the
    // adaptive layer recommended NONE because there is nothing to schedule).
    bool executionSkipped = false;
    std::string executionSkipReason;

    // Phase 17 feasibility verdict, identical to the text decided by the
    // real phase 17 verification block.
    std::optional<std::string> feasibilityResult;
};

// Writes exactly one JSON document to `out`. Deterministic key order.
void writeExperimentJson(std::ostream& out,
                         const Workload& workload,
                         const ExecutionResult& result,
                         const JsonExperimentData& data);

} // namespace experiment
} // namespace ahs

#endif // AHS_RTOS_EXPERIMENT_JSON_RESULT_WRITER_H