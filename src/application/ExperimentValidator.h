#pragma once

#include <optional>
#include <string>
#include <vector>

#include "adapters/WorkloadAdapter.h"
#include "ExperimentErrors.h"
#include "ExperimentRequest.h"

namespace ahs {
namespace app {

/*
 * Phase 19 centralized request validation.
 *
 * Every rule is checked before any engine component is invoked. An invalid
 * request never reaches the engine; the caller receives a deterministic,
 * descriptive set of structured errors. Invalid input is never replaced by
 * a default.
 */
struct ValidationReport {
    bool valid = true;
    std::vector<ExperimentError> errors;
};

class ExperimentValidator {
public:
    // Validates the complete request. Collects every violation in a
    // deterministic order (scheduler, core count, workload shape, file
    // availability, task definitions, scheduler-specific settings).
    [[nodiscard]] ValidationReport validate(
        const ExperimentRequest& request) const;

private:
    void validateTasks(const std::vector<TaskSpec>& tasks,
                       ValidationReport& report) const;
};

} // namespace app
} // namespace ahs