#include "ResponseMapper.h"

#include <sstream>
#include <string>

#include "../application/ExperimentErrors.h"
#include "../application/adapters/ResultAdapter.h"

namespace ahs {
namespace api {

namespace {

constexpr const char* kJsonContentType = "application/json; charset=utf-8";

HttpResponse mapFailure(const ahs::app::ExperimentResult& result,
                        int status, const std::string& code,
                        const std::string& category,
                        const std::string& message) {
    ApiError error =
        makeApiError(status, code, category, message, "");
    if (!result.errors.empty()) {
        const ahs::app::ExperimentError& first = result.errors.front();
        if (!first.code.empty()) {
            error.code = first.code;
        }
        error.category = ahs::app::errorCategoryName(first.category);
        if (!first.message.empty()) {
            error.message = first.message;
        }
        error.field = first.field;
    }
    return errorResponse(error);
}

} // namespace

HttpResponse ResponseMapper::map(
    const ahs::app::ExperimentResult& result,
    const std::string& experimentId) const {
    switch (result.status) {
        case ahs::app::ExperimentResult::Status::SUCCESS: {
            std::ostringstream body;
            const ahs::app::ResultAdapter adapter;
            if (!adapter.writePhase18Json(result, body, experimentId)) {
                return errorResponse(makeApiError(
                    500, "serialization_failed", "internal",
                    "The experiment result could not be serialized.",
                    "result"));
            }
            HttpResponse response;
            response.status = 200;
            response.headers["Content-Type"] = kJsonContentType;
            response.body = body.str();
            return response;
        }
        case ahs::app::ExperimentResult::Status::VALIDATION_FAILED:
            return mapFailure(result, 400, "validation_failed", "validation",
                              "The experiment request was rejected.");
        case ahs::app::ExperimentResult::Status::WORKLOAD_FAILED:
            return mapFailure(result, 400, "workload_failed", "workload",
                              "The workload could not be prepared.");
        case ahs::app::ExperimentResult::Status::FAILED:
            return mapFailure(result, 500, "experiment_failed", "internal",
                              "The experiment failed.");
    }
    return errorResponse(makeApiError(
        500, "internal_error", "internal",
        "The experiment result has an unknown status.", "result"));
}

} // namespace api
} // namespace ahs
