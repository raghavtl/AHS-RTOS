#pragma once

#include "../application/ExperimentResult.h"
#include "ApiErrors.h"
#include "HttpServer.h"

namespace ahs {
namespace api {

/*
 * Phase 20 response boundary: ExperimentResult to HTTP response.
 *
 * The success body is the authoritative Phase 18 JSON document produced by
 * the locked ResultAdapter (identical bytes to the CLI's JSON output for
 * the same experiment). Failures are mapped onto the fixed four-key error
 * envelope with a stable HTTP status:
 *
 *   SUCCESS            -> 200
 *   VALIDATION_FAILED  -> 400
 *   WORKLOAD_FAILED    -> 400
 *   FAILED             -> 500
 *
 * The first structured error of the result is surfaced verbatim (stable
 * Phase 19 codes and categories); a deterministic synthetic error is only
 * produced when the result carries none.
 */
class ResponseMapper {
public:
    // `experimentId` is an API-session correlation label (EXP-###); when
    // non-empty it is embedded in the success document so terminal and
    // dashboard can reference the same authoritative execution.
    [[nodiscard]] HttpResponse map(
        const ahs::app::ExperimentResult& result,
        const std::string& experimentId = std::string()) const;
};

} // namespace api
} // namespace ahs