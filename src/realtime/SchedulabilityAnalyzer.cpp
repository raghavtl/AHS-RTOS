#include "SchedulabilityAnalyzer.h"

#include <string>

namespace ahs {

AnalysisResult SchedulabilityAnalyzer::analyze(
    const Workload& workload,
    RealtimePolicy policy) const {
    switch (policy) {
        case RealtimePolicy::RATE_MONOTONIC:
            return rm_.analyze(workload);
        case RealtimePolicy::EDF:
            return edf_.analyze(workload);
    }

    AnalysisResult invalid;
    invalid.reason = "unknown real-time policy";
    return invalid;
}

} // namespace ahs
