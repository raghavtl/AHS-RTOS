#pragma once

#include "../application/ExperimentService.h"
#include "HttpServer.h"
#include "RequestMapper.h"
#include "ResponseMapper.h"

namespace ahs {
namespace api {

/*
 * Phase 20 routing layer.
 *
 * The API surface is deliberately minimal:
 *
 *   GET  /health       -> 200 {"status":"ok"}
 *   POST /experiments  -> 200 (Phase 18 JSON) | 400/500 error envelope
 *
 * Everything else is 404; a known path with the wrong method is 405 with
 * an Allow header. POST bodies must be JSON with Content-Type
 * application/json (415 otherwise); malformed JSON is 400 malformed_json.
 */
class ApiController {
public:
    ApiController(const ahs::app::ExperimentService& service,
                  const RequestMapper& mapper);

    [[nodiscard]] HttpResponse handle(const HttpRequest& request) const;

private:
    [[nodiscard]] HttpResponse handleExperiment(
        const HttpRequest& request) const;
    [[nodiscard]] HttpResponse health() const;

    const ahs::app::ExperimentService& service_;
    RequestMapper mapper_;
    ResponseMapper responses_;
};

} // namespace api
} // namespace ahs