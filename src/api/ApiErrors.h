#pragma once

#include <string>
#include <utility>

#include "ApiJson.h"
#include "HttpServer.h"

namespace ahs {
namespace api {

/*
 * Phase 20 structured API error model.
 *
 * Every failure escapes the boundary as one ApiError and is rendered as a
 * fixed four-key envelope:
 *
 *   {"error":{"code":"...","category":"...","message":"...","field":"..."}}
 *
 * The four keys are always present; `field` names the request field the
 * error is attached to ("" when not field-specific). Codes and categories
 * are stable machine-readable identifiers.
 */

struct ApiError {
    int httpStatus = 400;
    std::string code;
    std::string category = "request";
    std::string message;
    std::string field;
};

[[nodiscard]] inline ApiError makeApiError(int httpStatus,
                                           std::string code,
                                           std::string category,
                                           std::string message,
                                           std::string field) {
    ApiError error;
    error.httpStatus = httpStatus;
    error.code = std::move(code);
    error.category = std::move(category);
    error.message = std::move(message);
    error.field = std::move(field);
    return error;
}

// Serializes the fixed error envelope document (exactly four keys, in a
// fixed order), terminated by a newline like every other API document.
[[nodiscard]] inline std::string errorEnvelopeBody(const ApiError& error) {
    JsonValue document = JsonValue::makeObject();
    JsonValue inner = JsonValue::makeObject();
    inner.put("code", JsonValue::makeString(error.code));
    inner.put("category", JsonValue::makeString(error.category));
    inner.put("message", JsonValue::makeString(error.message));
    inner.put("field", JsonValue::makeString(error.field));
    document.put("error", std::move(inner));
    return document.serialize() + "\n";
}

// Full JSON error response (status, content type, envelope body).
[[nodiscard]] inline HttpResponse errorResponse(const ApiError& error) {
    HttpResponse response;
    response.status = error.httpStatus;
    response.headers["Content-Type"] = "application/json; charset=utf-8";
    response.body = errorEnvelopeBody(error);
    return response;
}

} // namespace api
} // namespace ahs