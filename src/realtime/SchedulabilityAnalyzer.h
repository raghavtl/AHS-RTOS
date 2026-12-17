#pragma once

#include "../workload/Workload.h"
#include "EDFAnalyzer.h"
#include "RMAnalyzer.h"
#include "RealtimeTypes.h"

namespace ahs {

/*
 * SchedulabilityAnalyzer
 *
 * Entry point for real-time schedulability analysis. It dispatches the
 * workload to the analysis for the requested policy and returns a structured
 * AnalysisResult. The analyzer performs no execution and makes no dispatch
 * decisions.
 */
class SchedulabilityAnalyzer {
public:
    [[nodiscard]] AnalysisResult analyze(
        const Workload& workload,
        RealtimePolicy policy) const;

private:
    RMAnalyzer rm_;
    EDFAnalyzer edf_;
};

} // namespace ahs
