#pragma once

#include <optional>

#include "../application/ExperimentRequest.h"
#include "ApiErrors.h"
#include "ApiJson.h"

namespace ahs {
namespace api {

/*
 * Phase 20 request boundary: JSON document to ExperimentRequest.
 *
 * The mapper is the single enforcement point for the HTTP API contract:
 * every field is type-checked and range-checked, unknown fields are
 * rejected, and the Phase 19 validator's deterministic rule set is
 * mirrored here so the layer closest to the caller produces the stable
 * error codes. Fail-fast: the first violation (in a fixed order) is
 * reported; no partial request ever reaches the service.
 *
 * Request shape:
 *
 *   {
 *     "scheduler": "phase17",              // required, one of the 15 ids
 *     "workload": {                        // required object
 *       "file": "path",                    // XOR with tasks
 *       "tasks": [ { "id": 1, "arrival": 0, "priority": 2,
 *                    "deadline": 20, "period": 20, "wcet": 11,
 *                    "phases": [{"type": "cpu", "duration": 8}] } ]
 *     },
 *     "cores": 2,                          // optional, 1..64
 *     "quantum": 3,                        // optional, only with "rr"
 *     "experimentName": "...",             // optional metadata (ignored)
 *     "description": "...",
 *     "metadata": { "key": "value" }
 *   }
 */
class RequestMapper {
public:
    // On failure returns nullopt and fills `error` (httpStatus 400).
    [[nodiscard]] std::optional<ahs::app::ExperimentRequest> map(
        const JsonValue& document, ApiError& error) const;
};

} // namespace api
} // namespace ahs