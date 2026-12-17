/*
 * AHS-RTOS control terminal - report module.
 *
 * Renders the master terminal demonstration from the authoritative Phase 18
 * document the REST API returned for the recorded experiment, and provides
 * the deterministic scheduler-comparison engine shared by the `compare`
 * command and the report's section 14.
 *
 * This module is PURE PRESENTATION over authoritative data:
 *   - every number is read from the recorded JSON document (engine result);
 *   - queue snapshots and timeline rows are derived deterministically from
 *     the recorded event stream and explicitly labelled as reconstructed;
 *   - nothing is estimated, sampled or fabricated, and no scheduling logic
 *     is duplicated here (comparison rows come from real engine runs).
 */

#ifndef AHS_CTL_REPORT_H_
#define AHS_CTL_REPORT_H_

#include <functional>
#include <iosfwd>
#include <string>
#include <vector>

#include "util.h"

namespace ctl {
namespace report {

// One per-scheduler outcome of a real engine run of the staged workload.
struct ComparisonRow {
    std::string scheduler;
    std::string resolved;
    bool error = false;
    bool skipped = false;
    std::string message;
    std::vector<long long> rankingKey;
    bool responseFirst = false;
    long long hardMisses = 0;
    bool analyticProof = false;
    long long tieBreakPriority = 0;
    long long latencyCount = 0;
    long long responseCount = 0;
    long long turnaround = 0;
    long long waiting = 0;
    long long response = 0;
    long long met = 0;
    long long assessed = 0;
    long long quantum = 0;
    std::string coreQuanta;
    std::string theory;
    long long deadlineMisses = 0;
    long long totalTime = 0;
    long long migrations = 0;
    long long steals = 0;
    long long contextSwitches = 0;
    double capacityUtilization = 0.0;
    long long completed = 0;
    bool evaluable = false;
};

// Result of one engine run as observed through the API.
struct ApiRunResult {
    bool ok = false;
    int status = 0;
    std::string transportError;
    std::string code;
    std::string field;
    JsonValue document;
};

// Executes one experiment for a given scheduler via the caller-provided
// mechanism (the command layer owns the staged request and HTTP transport).
using ApiRunner =
    std::function<ApiRunResult(const std::string& scheduler, long long cores)>;

// Runs the same staged workload across `schedulers` (real engine runs).
// When `silent` is false, one progress line is printed per run.
std::vector<ComparisonRow> buildComparison(const ApiRunner& runner,
                                           const std::vector<std::string>&
                                               schedulers,
                                           long long cores,
                                           std::ostream& log,
                                           bool silent);

// Renders the RESULTS table and the BEST FOR THIS WORKLOAD verdict.
const ComparisonRow* bestComparisonRow(const std::vector<ComparisonRow>& rows);
void printComparisonOutcome(const std::vector<ComparisonRow>& rows,
                            std::ostream& out);

void printWorkloadClassification(const JsonValue& profile, std::ostream& out);
void printRecordedScheduler(const JsonValue& doc, std::ostream& out);

// Whether the recorded document skipped execution (empty or excluded
// workload) - causes execution-dependent sections to render a fallback state.
bool executionSkipped(const JsonValue& doc);

// Rendering the complete master demonstration for the recorded document.
// `comparisonRows` is optional ({@link section 13}); it is rendered from it
// when present.
void renderReport(const JsonValue& doc,
                  const std::vector<ComparisonRow>& comparisonRows);

/*
 * Report eligibility gate (checked BEFORE any report content is rendered).
 *
 * Returns an empty string when the recorded document is eligible for a full
 * report; otherwise a full explanation of the rejecting condition, suitable
 * for a rejection page. The command layer prints the rejection and stops.
 */
std::string reportEligibilityFailure(const JsonValue& doc);

}  // namespace report
}  // namespace ctl

#endif  // AHS_CTL_REPORT_H_
