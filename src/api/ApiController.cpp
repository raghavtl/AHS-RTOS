#include "ApiController.h"

#include <string>

#include "../application/SchedulerNames.h"
#include "ApiErrors.h"
#include "ApiJson.h"
#include "StaticAssets.h"

namespace ahs {
namespace api {

namespace {

const char* kJsonContentType = "application/json; charset=utf-8";

// Normalizes a Content-Type header value to its bare media type (lower
// case, parameters stripped).
std::string mediaTypeOf(const std::string& headerValue) {
    const std::size_t semi = headerValue.find(';');
    const std::string base =
        semi == std::string::npos ? headerValue : headerValue.substr(0, semi);
    std::size_t begin = 0;
    while (begin < base.size() &&
           (base[begin] == ' ' || base[begin] == '\t')) {
        ++begin;
    }
    std::size_t end = base.size();
    while (end > begin && (base[end - 1] == ' ' || base[end - 1] == '\t')) {
        --end;
    }
    std::string result = base.substr(begin, end - begin);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return result;
}

HttpResponse methodNotAllowed(const std::string& allow) {
    ApiError error = makeApiError(
        405, "method_not_allowed", "http",
        "The HTTP method is not allowed for this endpoint.", "");
    HttpResponse response = errorResponse(error);
    response.headers["Allow"] = allow;
    return response;
}

} // namespace

ApiController::ApiController(const ahs::app::ExperimentService& service,
                             const RequestMapper& mapper,
                             std::size_t firstExperimentNumber)
    : service_(service),
      mapper_(mapper),
      experimentCounter_(firstExperimentNumber) {}

HttpResponse ApiController::handle(const HttpRequest& request) const {
    if (request.method == HttpMethod::GET) {
        if (request.target == "/health") {
            return health();
        }
        if (request.target == "/") {
            return dashboardPage();
        }
        if (request.target.compare(0, 8, "/assets/") == 0) {
            return dashboardAsset(request);
        }
        if (request.target == "/experiments") {
            return methodNotAllowed("POST");
        }
        if (request.target == "/schedulers") {
            return schedulers();
        }
    } else if (request.method == HttpMethod::POST) {
        if (request.target == "/experiments") {
            return handleExperiment(request);
        }
        if (request.target == "/health") {
            return methodNotAllowed("GET");
        }
        if (request.target == "/schedulers") {
            return methodNotAllowed("GET");
        }
    } else {
        // Unknown method token: method policy applies to known paths.
        if (request.target == "/health") {
            return methodNotAllowed("GET");
        }
        if (request.target == "/experiments") {
            return methodNotAllowed("POST");
        }
        if (request.target == "/schedulers") {
            return methodNotAllowed("GET");
        }
    }
    return errorResponse(makeApiError(
        404, "not_found", "http",
        "The requested resource was not found.", ""));
}

HttpResponse ApiController::handleExperiment(
    const HttpRequest& request) const {
    const auto contentType = request.headers.find("content-type");
    if (contentType == request.headers.end() ||
        mediaTypeOf(contentType->second) != "application/json") {
        return errorResponse(makeApiError(
            415, "unsupported_media_type", "http",
            "The request Content-Type must be 'application/json'.", ""));
    }

    JsonValue document;
    JsonParseError parseError;
    if (!parseJson(request.body, document, parseError)) {
        return errorResponse(makeApiError(
            400, "malformed_json", "request",
            "Invalid JSON at line " + std::to_string(parseError.line) +
                ", column " + std::to_string(parseError.column) + ": " +
                parseError.message + ".",
            ""));
    }

    ApiError error;
    const auto requestModel = mapper_.map(document, error);
    if (!requestModel.has_value()) {
        return errorResponse(error);
    }

    const ahs::app::ExperimentResult result = service_.run(*requestModel);
    // Only successful experiments consume an identity; failed runs map
    // through the error envelope without one.
    const std::string identity =
        result.status == ahs::app::ExperimentResult::Status::SUCCESS
            ? nextExperimentId()
            : std::string();
    return responses_.map(result, identity);
}

std::string ApiController::nextExperimentId() const {
    // Stable, sequential, session-scoped correlation identity. The server
    // is single-threaded so this increments deterministically per request;
    // the engine itself owns no identity concept.
    const std::size_t number = experimentCounter_++;
    const std::string digits =
        number < 1000 ? (number < 100 ? (number < 10 ? "00" : "0")
                                      : "")
                      : "";
    return "EXP-" + digits + std::to_string(number);
}

HttpResponse ApiController::health() const {
    JsonValue document = JsonValue::makeObject();
    document.put("status", JsonValue::makeString("ok"));
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = kJsonContentType;
    response.body = document.serialize() + "\n";
    return response;
}

HttpResponse ApiController::schedulers() const {
    JsonValue document = JsonValue::makeObject();
    JsonValue list = JsonValue::makeArray();
    for (const ahs::app::SchedulerDescriptor& entry :
         ahs::app::publicSchedulers()) {
        JsonValue item = JsonValue::makeObject();
        item.put("id", JsonValue::makeString(entry.id));
        item.put("name", JsonValue::makeString(entry.name));
        list.push(item);
    }
    document.put("schedulers", list);
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = kJsonContentType;
    response.body = document.serialize() + "\n";
    return response;
}

HttpResponse ApiController::dashboardPage() const {
    const auto asset = loadDashboardAsset("index.html");
    if (!asset.has_value()) {
        return errorResponse(makeApiError(
            500, "internal_error", "internal",
            "The dashboard page could not be loaded.", ""));
    }
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = asset->contentType;
    response.body = asset->body;
    return response;
}

HttpResponse ApiController::dashboardAsset(const HttpRequest& request) const {
    // request.target is a bare path without the query string; Assets
    // are whitelisted, so any traversal or unknown name yields 404.
    const std::string relativeName = request.target.substr(8);
    const auto asset = loadDashboardAsset(relativeName);
    if (!asset.has_value()) {
        return errorResponse(makeApiError(
            404, "not_found", "http",
            "The requested dashboard asset was not found.", ""));
    }
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = asset->contentType;
    response.body = asset->body;
    return response;
}

} // namespace api
} // namespace ahs