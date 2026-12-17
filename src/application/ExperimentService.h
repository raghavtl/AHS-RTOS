#pragma once

#include "ExperimentRequest.h"
#include "ExperimentResult.h"

namespace ahs {
namespace app {

/*
 * Phase 19 experiment orchestration service.
 *
 * The single entry point for running an experiment:
 *
 *     validate request
 *         -> prepare workload
 *         -> resolve scheduler plan
 *         -> run analysis + execution
 *         -> assemble the complete result
 *
 * The service contains no scheduler, execution, or analysis algorithms; it
 * coordinates the existing Phase 1-18 engine through the adapters. It holds
 * no mutable global state, so distinct requests are fully isolated and the
 * service can evolve toward concurrent experiments.
 */
class ExperimentService {
public:
    ExperimentService() = default;

    // Runs the request and returns the complete result. Never throws for
    // request-level problems; structured errors are returned in the result.
    [[nodiscard]] ExperimentResult run(const ExperimentRequest& request,
                                       bool classifyOnly = false) const;
};

} // namespace app
} // namespace ahs
