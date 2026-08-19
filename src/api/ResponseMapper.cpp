#include "ResponseMapper.h"

#include <sstream>
#include <string>

#include "../application/adapters/ResultAdapter.h"
#include "../application/ExperimentErrors.h"

namespace ahs {
namespace api {

namespace {

const char* kJsonContentType = "application/json; charset=utf-8";

HttpResponse errorFromResult(const ahs::app::ExperimentResult& result,
                             int status, const std::string& fallbackCode,
                             const std::string& fallbackCategory,
                             const std::string& fallbackMessage) {
    ApiError error;
    error.httpStatus = status;
    error.code = fallbackCode;
    error.category = fallbackCategory;
    error.message = fallbackMessage;
    if (!result.errors.empty()) {
        const ahs::app::ExperimentError& first = result.errors.front();
        error.code = first.code.empty() ? fallbackCode : first.code;
        error.category =
            ahs::app::errorCategoryName(first.category);
        error.message = first.message.empty() ? fallbackMessage
                                              : first.message;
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
            if (!result.jsonSerializable()) {
                return errorResponse(makeApiError(
                    500, "internal_error", "internal",
                    "The experiment result could not be serialized.", ""));
            }
            std::ostringstream body;
            const ahs::app::ResultAdapter adapter;
            if (!adapter.writePhase18Json(result, body, experimentId)) {
                return errorResponse(makeApiError(
                    500, "internal_error", "internal",
                    "The experiment result could not be serialized.", ""));
            }
            HttpResponse response;
            response.status = 200;
            response.headers["Content-Type"] = kJsonContentType;
            response.body = body.str();
            return response;
        }
        case ahs::app::ExperimentResult::Status::VALIDATION_FAILED:
            return errorFromResult(
                result, 400, "validation_failed", "validation",
                "The request was rejected.");
        case ahs::app::ExperimentResult::Status::WORKLOAD_FAILED:
            return errorFromResult(
                result, 400, "workload_failed", "workload",
                "The workload could not be prepared.");
        case ahs::app::ExperimentResult::Status::FAILED:
            return errorFromResult(
                result, 500, "experiment_failed", "internal",
                "The experiment failed.");
    }
    return errorResponse(makeApiError(
        500, "internal_error", "internal",
        "The experiment result could not be mapped.", ""));
}

} // namespace api
} // namespace ahs