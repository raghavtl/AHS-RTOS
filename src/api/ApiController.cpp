#include "ApiController.h"

#include <string>
#include <filesystem>
#include <limits>

#include "../application/SchedulerNames.h"
#include "../benchmark/BenchmarkComparison.h"
#include "../benchmark/BenchmarkExporter.h"
#include "../benchmark/BenchmarkProfile.h"
#include "../benchmark/BenchmarkReproducibility.h"
#include "../benchmark/BenchmarkRunner.h"
#include "../benchmark/BenchmarkValidator.h"
#include "../execution/ExecutionEngine.h"
#include "../reproducibility/ExperimentCanonical.h"
#include "../reproducibility/ExperimentIdentity.h"
#include "../reproducibility/ExperimentManifest.h"
#include "../reproducibility/ExperimentStore.h"
#include "../reproducibility/ReplayService.h"
#include "../reproducibility/SoftwareIdentity.h"
#include "../validation/ExperimentValidator.h"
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
                             std::size_t firstExperimentNumber,
                             std::string benchmarkStoreBaseDir,
                             std::string experimentStoreBaseDir)
    : service_(service),
      mapper_(mapper),
      benchmarkStore_(std::move(benchmarkStoreBaseDir)),
      experimentStore_(std::move(experimentStoreBaseDir)),
      experimentCounter_(firstExperimentNumber) {}

HttpResponse ApiController::handle(const HttpRequest& request) const {
    if (request.method == HttpMethod::GET) {
        if (request.target == "/health") {
            return health();
        }
        if (request.target == "/version") {
            return handleVersion(request);
        }
        if (request.target == "/") {
            return dashboardPage();
        }
        if (request.target.compare(0, 8, "/assets/") == 0) {
            return dashboardAsset(request);
        }
        if (request.target == "/experiments" || request.target == "/comparisons/run" ||
            request.target == "/workloads/classify") {
            return methodNotAllowed("POST");
        }
        if (request.target == "/experiments/list") {
            return handleExperimentList(request);
        }
        if (request.target.rfind("/experiments/", 0) == 0) {
            std::string rest = request.target.substr(13);
            size_t slash = rest.find('/');
            std::string id = slash == std::string::npos ? rest : rest.substr(0, slash);
            std::string suffix = slash == std::string::npos ? "" : rest.substr(slash);
            if (!isExperimentIdValid(id)) {
                return errorResponse(makeApiError(404, "not_found", "http", "The requested resource was not found.", ""));
            }
            if (suffix.empty()) {
                return handleExperimentGet(request, id);
            } else if (suffix == "/manifest") {
                return handleExperimentManifest(request, id);
            } else if (suffix == "/request") {
                return handleExperimentRequest(request, id);
            } else if (suffix == "/result") {
                return handleExperimentResult(request, id);
            } else if (suffix == "/replay") {
                return methodNotAllowed("POST");
            } else if (suffix == "/validate") {
                return methodNotAllowed("POST");
            } else {
                return errorResponse(makeApiError(404, "not_found", "http", "The requested resource was not found.", ""));
            }
        }
        if (request.target == "/schedulers") {
            return schedulers();
        }
        if (request.target == "/benchmarks/profiles") {
            return handleBenchmarkProfiles(request);
        }
        if (request.target == "/benchmarks") {
            return handleBenchmarkList(request);
        }
        if (request.target.rfind("/benchmarks/", 0) == 0) {
            std::string rest = request.target.substr(12);
            // rest is {id} or {id}/...
            size_t slash = rest.find('/');
            std::string id = slash == std::string::npos ? rest : rest.substr(0, slash);
            std::string suffix = slash == std::string::npos ? "" : rest.substr(slash);
            if (!isBenchmarkIdValid(id)) {
                return errorResponse(makeApiError(404, "not_found", "http", "The requested resource was not found.", ""));
            }
            if (suffix.empty()) {
                return handleBenchmarkGet(request, id);
            } else if (suffix == "/summary") {
                return handleBenchmarkSummary(request, id);
            } else if (suffix == "/raw") {
                return handleBenchmarkRaw(request, id);
            } else if (suffix == "/csv") {
                return handleBenchmarkCsv(request, id);
            } else if (suffix == "/replay") {
                return methodNotAllowed("POST");
            } else {
                return errorResponse(makeApiError(404, "not_found", "http", "The requested resource was not found.", ""));
            }
        }
        if (request.target == "/benchmarks/profiles/") {
            return errorResponse(makeApiError(404, "not_found", "http", "The requested resource was not found.", ""));
        }
    } else if (request.method == HttpMethod::POST) {
        if (request.target == "/experiments" || request.target == "/comparisons/run" ||
            request.target == "/workloads/classify") {
            return handleExperiment(request);
        }
        if (request.target == "/experiments/validate") {
            return handleExperimentValidate(request);
        }
        if (request.target.rfind("/experiments/", 0) == 0) {
            std::string rest = request.target.substr(13);
            size_t slash = rest.find('/');
            std::string id = slash == std::string::npos ? rest : rest.substr(0, slash);
            std::string suffix = slash == std::string::npos ? "" : rest.substr(slash);
            if (suffix == "/replay") {
                if (!isExperimentIdValid(id)) {
                    return errorResponse(makeApiError(404, "not_found", "http", "The requested resource was not found.", ""));
                }
                return handleExperimentReplay(request, id);
            }
            if (suffix == "/validate") {
                if (!isExperimentIdValid(id)) {
                    return errorResponse(makeApiError(404, "not_found", "http", "The requested resource was not found.", ""));
                }
                auto result = handleExperimentGet(request, id);
                if (result.status != 200) return result;
                HttpRequest validation;
                validation.headers["content-type"] = "application/json";
                validation.body = std::move(result.body);
                HttpResponse checked = handleExperimentValidate(validation);
                if (checked.status != 200) return checked;
                const auto manifest = experimentStore_.loadManifest(id);
                JsonValue report;
                JsonParseError reportError;
                if (!manifest || !parseJson(checked.body, report, reportError)) {
                    return errorResponse(makeApiError(500, "corrupted_result", "persistence",
                        "The stored validation report is unavailable.", "experimentId"));
                }
                if (!manifest->validated) {
                    JsonValue errors = *report.find("errors");
                    for (const auto& issue : manifest->validationErrors) {
                        errors.push(JsonValue::makeString(issue));
                    }
                    report.put("errors", std::move(errors));
                    report.put("valid", JsonValue::makeBoolean(false));
                }
                report.put("experimentId", JsonValue::makeString(id));
                report.put("crossValidation", JsonValue::makeString("stored_manifest_and_structure"));
                checked.body = report.serialize() + "\n";
                return checked;
            }
            if (suffix.empty()) {
                return methodNotAllowed("GET");
            }
        }
        if (request.target == "/benchmarks") {
            return handleBenchmarkCreate(request);
        }
        if (request.target.rfind("/benchmarks/", 0) == 0) {
            std::string rest = request.target.substr(12);
            size_t slash = rest.find('/');
            std::string id = slash == std::string::npos ? rest : rest.substr(0, slash);
            std::string suffix = slash == std::string::npos ? "" : rest.substr(slash);
            if (suffix == "/replay") {
                if (!isBenchmarkIdValid(id)) {
                    return errorResponse(makeApiError(404, "not_found", "http", "The requested resource was not found.", ""));
                }
                return handleBenchmarkReplay(request, id);
            }
            if (suffix.empty()) {
                return methodNotAllowed("GET");
            }
        }
        if (request.target == "/health") {
            return methodNotAllowed("GET");
        }
        if (request.target == "/version") {
            return methodNotAllowed("GET");
        }
        if (request.target == "/schedulers") {
            return methodNotAllowed("GET");
        }
        if (request.target == "/benchmarks/profiles") {
            return methodNotAllowed("GET");
        }
        if (request.target == "/experiments/list") {
            return methodNotAllowed("GET");
        }
    } else {
        // Unknown method token: method policy applies to known paths.
        if (request.target == "/health") {
            return methodNotAllowed("GET");
        }
        if (request.target == "/version") {
            return methodNotAllowed("GET");
        }
        if (request.target == "/experiments" || request.target == "/comparisons/run" ||
            request.target == "/workloads/classify") {
            return methodNotAllowed("POST");
        }
        if (request.target == "/experiments/list") {
            return methodNotAllowed("GET");
        }
        if (request.target.rfind("/experiments/", 0) == 0) {
            std::string rest = request.target.substr(13);
            size_t slash = rest.find('/');
            std::string suffix = slash == std::string::npos ? "" : rest.substr(slash);
            if (suffix == "/replay") {
                return methodNotAllowed("POST");
            } else if (suffix == "/validate") {
                return methodNotAllowed("POST");
            } else if (suffix.empty() || suffix == "/manifest" || suffix == "/request" || suffix == "/result") {
                return methodNotAllowed("GET");
            }
        }
        if (request.target == "/schedulers") {
            return methodNotAllowed("GET");
        }
        if (request.target == "/benchmarks") {
            // POST is the allowed for /benchmarks; GET also allowed. For unknown method, return 405 with both?
            return methodNotAllowed("GET, POST");
        }
        if (request.target == "/benchmarks/profiles") {
            return methodNotAllowed("GET");
        }
        if (request.target.rfind("/benchmarks/", 0) == 0) {
            std::string rest = request.target.substr(12);
            size_t slash = rest.find('/');
            std::string suffix = slash == std::string::npos ? "" : rest.substr(slash);
            if (suffix == "/replay") {
                return methodNotAllowed("POST");
            } else if (suffix.empty()) {
                return methodNotAllowed("GET");
            } else if (suffix == "/summary" || suffix == "/raw" || suffix == "/csv") {
                return methodNotAllowed("GET");
            }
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

    const bool classifyOnly = request.target == "/workloads/classify";
    const ahs::app::ExperimentResult result = service_.run(*requestModel, classifyOnly);
    if (classifyOnly || request.target == "/comparisons/run") {
        return responses_.map(result, "");
    }
    if (result.status != ahs::app::ExperimentResult::Status::SUCCESS || !result.workloadSnapshot) {
        return responses_.map(result, "");
    }
    const auto sw = ahs::reproducibility::SoftwareIdentity::current();
    const auto identity = ahs::reproducibility::ExperimentIdentityGenerator::generate(
        *requestModel, *result.workloadSnapshot, sw);
    auto manifest = ahs::reproducibility::ManifestBuilder::build(*requestModel, result, identity, sw);
    const auto validation = ahs::validation::ExperimentValidator::validate(
        *requestModel, *result.workloadSnapshot, result);
    manifest.validated = validation.valid;
    manifest.validationErrors = validation.errors;
    const auto requestJson = document.serialize();

    // The directory creation is the reservation. If a second server
    // took the probed ID, retry without rerunning or overwriting either result.
    using SaveStatus = ahs::reproducibility::ExperimentStore::SaveStatus;
    for (;;) {
        const auto id = nextExperimentId();
        manifest.identity.experimentId = id;
        HttpResponse response = responses_.map(result, id);
        if (response.status != 200) return response;
        std::string storeError;
        const auto saved = experimentStore_.storeManifest(manifest, requestJson, response.body, storeError);
        if (saved == SaveStatus::IdInUse) continue;
        if (saved == SaveStatus::Failed) {
            return errorResponse(makeApiError(500, "experiment_persistence_failed", "persistence",
                                              "The experiment result could not be saved.", "experimentId"));
        }
        response.headers["X-Experiment-Id"] = id;
        response.headers["X-Config-Hash"] = identity.configHash;
        response.headers["X-Workload-Hash"] = identity.workloadHash;
        response.headers["X-Result-Hash"] = manifest.resultHash;
        response.headers["X-Software-Version"] = sw.projectVersion;
        response.headers["X-Git-Commit"] = sw.gitCommit;
        response.headers["X-Schema-Version"] = std::to_string(ahs::reproducibility::kManifestSchemaVersion);
        return response;
    }
}

std::string ApiController::nextExperimentId() const {
    for (;;) {
        const std::string number = std::to_string(experimentCounter_++);
        const std::string id = "EXP-" + std::string(number.size() < 3 ? 3 - number.size() : 0, '0') + number;
        if (!experimentStore_.recordPathExists(id)) {
            return id;
        }
    }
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
    const auto encode = [](const std::vector<ahs::app::SchedulerDescriptor>& schedulers) {
        JsonValue list = JsonValue::makeArray();
        for (const auto& entry : schedulers) {
            JsonValue item = JsonValue::makeObject();
            item.put("id", JsonValue::makeString(entry.id));
            item.put("name", JsonValue::makeString(entry.name));
            list.push(item);
        }
        return list;
    };
    document.put("schedulers", encode(ahs::app::publicSchedulers()));
    document.put("advanced", encode(ahs::app::advancedSchedulers()));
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

bool ApiController::isBenchmarkIdValid(const std::string& id) const {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id) {
        bool ok = (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_';
        if (!ok) return false;
    }
    if (id.find("..") != std::string::npos) return false;
    return true;
}

HttpResponse ApiController::handleBenchmarkProfiles(const HttpRequest& request) const {
    (void)request;
    JsonValue doc = benchmarkResponder_.mapProfiles();
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = kJsonContentType;
    response.body = doc.serialize() + "\n";
    return response;
}

HttpResponse ApiController::handleBenchmarkList(const HttpRequest& request) const {
    (void)request;
    auto ids = benchmarkStore_.listIds();
    JsonValue doc = benchmarkResponder_.mapList(ids);
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = kJsonContentType;
    response.body = doc.serialize() + "\n";
    return response;
}

HttpResponse ApiController::handleBenchmarkGet(const HttpRequest& request, const std::string& id) const {
    (void)request;
    if (!benchmarkStore_.exists(id)) {
        return errorResponse(makeApiError(404, "not_found", "http", "Benchmark '" + id + "' not found.", "benchmark_id"));
    }
    if (benchmarkStore_.isCorrupted(id)) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "The stored benchmark result is corrupted.", "benchmark_id"));
    }
    std::string staleDetails;
    if (benchmarkStore_.isStale(id, staleDetails)) {
        return errorResponse(makeApiError(500, "stale_result", "persistence", "The stored benchmark result is stale: " + staleDetails, "benchmark_id"));
    }
    auto manifest = benchmarkStore_.loadManifest(id);
    if (!manifest.has_value()) {
        return errorResponse(makeApiError(404, "not_found", "http", "Benchmark '" + id + "' not found.", "benchmark_id"));
    }
    // Load summary as well to check stale? We return the dataset-style JSON derived from stored files if available.
    // For simplicity, return the stored manifest directly plus try to build dataset view if possible.
    // If summary/csv missing, still return manifest.
    // Priority: if we can reconstruct dataset by reading raw, return mapped dataset; else return manifest.
    // Attempt to load raw to see if valid dataset exists; if not, just return manifest text.
    // The store's dataset persistence was via BenchmarkExporter which writes manifest, summary, raw, csv.
    // We will return the manifest JSON as-is for GET /benchmarks/{id} but with extra field "manifest" parsed.
    // To keep consistent with POST response shape, we try to parse manifest and enrich with summary if present.
    JsonValue doc;
    JsonParseError err;
    if (!parseJson(*manifest, doc, err)) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "The stored manifest could not be parsed.", "benchmark_id"));
    }
    // If summary exists, merge comparison-like data? Keep manifest as body to avoid complexity.
    // Return manifest directly (authoritative persisted file) with 200.
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = kJsonContentType;
    response.body = *manifest;
    if (!response.body.empty() && response.body.back() != '\n') response.body.push_back('\n');
    return response;
}

HttpResponse ApiController::handleBenchmarkSummary(const HttpRequest& request, const std::string& id) const {
    (void)request;
    if (!benchmarkStore_.exists(id)) {
        return errorResponse(makeApiError(404, "not_found", "http", "Benchmark '" + id + "' not found.", "benchmark_id"));
    }
    if (benchmarkStore_.isCorrupted(id)) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "The stored benchmark result is corrupted.", "benchmark_id"));
    }
    std::string staleDetails;
    if (benchmarkStore_.isStale(id, staleDetails)) {
        return errorResponse(makeApiError(500, "stale_result", "persistence", "The stored benchmark result is stale: " + staleDetails, "benchmark_id"));
    }
    auto summary = benchmarkStore_.loadSummary(id);
    if (!summary.has_value()) {
        return errorResponse(makeApiError(404, "not_found", "http", "Benchmark summary not found.", "benchmark_id"));
    }
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = kJsonContentType;
    response.body = *summary;
    if (!response.body.empty() && response.body.back() != '\n') response.body.push_back('\n');
    return response;
}

HttpResponse ApiController::handleBenchmarkRaw(const HttpRequest& request, const std::string& id) const {
    (void)request;
    if (!benchmarkStore_.exists(id)) {
        return errorResponse(makeApiError(404, "not_found", "http", "Benchmark '" + id + "' not found.", "benchmark_id"));
    }
    if (benchmarkStore_.isCorrupted(id)) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "The stored benchmark result is corrupted.", "benchmark_id"));
    }
    std::string staleDetails;
    if (benchmarkStore_.isStale(id, staleDetails)) {
        return errorResponse(makeApiError(500, "stale_result", "persistence", "The stored benchmark result is stale: " + staleDetails, "benchmark_id"));
    }
    auto raw = benchmarkStore_.loadRaw(id);
    if (!raw.has_value()) {
        return errorResponse(makeApiError(404, "not_found", "http", "Benchmark raw results not found.", "benchmark_id"));
    }
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = kJsonContentType;
    response.body = *raw;
    if (!response.body.empty() && response.body.back() != '\n') response.body.push_back('\n');
    return response;
}

HttpResponse ApiController::handleBenchmarkCsv(const HttpRequest& request, const std::string& id) const {
    (void)request;
    if (!benchmarkStore_.exists(id)) {
        return errorResponse(makeApiError(404, "not_found", "http", "Benchmark '" + id + "' not found.", "benchmark_id"));
    }
    if (benchmarkStore_.isCorrupted(id)) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "The stored benchmark result is corrupted.", "benchmark_id"));
    }
    std::string staleDetails;
    if (benchmarkStore_.isStale(id, staleDetails)) {
        return errorResponse(makeApiError(500, "stale_result", "persistence", "The stored benchmark result is stale: " + staleDetails, "benchmark_id"));
    }
    auto csv = benchmarkStore_.loadCsv(id);
    if (!csv.has_value()) {
        return errorResponse(makeApiError(404, "not_found", "http", "Benchmark CSV not found.", "benchmark_id"));
    }
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = "text/csv; charset=utf-8";
    response.body = *csv;
    return response;
}

HttpResponse ApiController::handleBenchmarkReplay(const HttpRequest& request, const std::string& id) const {
    // Replay expects optional JSON body with profile, scheduler, cores, seed or empty -> replay first cell deterministically
    if (!benchmarkStore_.exists(id)) {
        return errorResponse(makeApiError(404, "not_found", "http", "Benchmark '" + id + "' not found.", "benchmark_id"));
    }
    if (benchmarkStore_.isCorrupted(id)) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "The stored benchmark result is corrupted.", "benchmark_id"));
    }
    std::string staleDetails;
    if (benchmarkStore_.isStale(id, staleDetails)) {
        return errorResponse(makeApiError(500, "stale_result", "persistence", "The stored benchmark result is stale: " + staleDetails, "benchmark_id"));
    }
    // If body is empty, use defaults from stored manifest's first run
    JsonValue bodyDoc;
    if (!request.body.empty()) {
        const auto ct = request.headers.find("content-type");
        if (ct != request.headers.end() && mediaTypeOf(ct->second) != "application/json") {
            return errorResponse(makeApiError(415, "unsupported_media_type", "http", "The request Content-Type must be 'application/json'.", ""));
        }
        JsonParseError parseError;
        if (!parseJson(request.body, bodyDoc, parseError)) {
            return errorResponse(makeApiError(400, "malformed_json", "request", "Invalid JSON at line " + std::to_string(parseError.line) + ", column " + std::to_string(parseError.column) + ": " + parseError.message + ".", ""));
        }
        if (!bodyDoc.isObject()) {
            return errorResponse(makeApiError(400, "invalid_request", "validation", "The request body must be a JSON object.", ""));
        }
        const char* allowed[] = {"profile","scheduler","cores","seed","task_count","utilization_target"};
        for (auto& k: bodyDoc.keys()) {
            bool ok=false;
            for (auto* f: allowed) if (k==f) ok=true;
            if (!ok) return errorResponse(makeApiError(400,"unknown_field","validation","Unknown field '"+k+"'.",k));
        }
    }

    // Load manifest to extract benchmark config for verification
    auto manifestText = benchmarkStore_.loadManifest(id);
    if (!manifestText.has_value()) {
        return errorResponse(makeApiError(500, "internal_error", "internal", "Cannot load benchmark manifest.", ""));
    }
    JsonValue manifest;
    JsonParseError perr;
    if (!parseJson(*manifestText, manifest, perr)) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "Manifest corrupted.", ""));
    }
    // Determine replay parameters: try to extract first run info if body doesn't specify
    std::string profile = "balanced";
    std::string scheduler = "edf";
    int cores = 2;
    int seed = 42;
    int taskCount = 5;
    double util = -1.0;
    if (const auto* config = manifest.find("config")) {
        if (const auto* target = config->find("utilizationTarget")) {
            util = target->asNumber().value_or(-1.0);
        }
    }
    // Try to read from stored runs[0] if available
    const JsonValue* runs = manifest.find("runs");
    if (runs && runs->isArray() && !runs->asArray()->empty()) {
        const JsonValue& first = (*runs->asArray())[0];
        if (auto* v = first.find("profile")) if (auto* s=v->asString()) profile=*s;
        if (auto* v = first.find("scheduler")) if (auto* s=v->asString()) scheduler=*s;
        if (auto* v = first.find("cores")) if (auto i=v->asInteger()) cores=(int)*i;
        if (auto* v = first.find("seed")) if (auto i=v->asInteger()) seed=(int)*i;
        if (auto* v = first.find("taskCount")) if (auto i=v->asInteger()) taskCount=(int)*i;
    }
    // Override from bodyDoc if present
    if (auto* v = bodyDoc.find("profile")) if (auto* s=v->asString()) profile=*s;
    if (auto* v = bodyDoc.find("scheduler")) if (auto* s=v->asString()) scheduler=*s;
    if (auto* v = bodyDoc.find("cores")) { if (auto i=v->asInteger()) cores=(int)*i; else return errorResponse(makeApiError(400,"invalid_cores","validation","cores must be integer","cores")); }
    if (auto* v = bodyDoc.find("seed")) { if (auto i=v->asInteger()) seed=(int)*i; else return errorResponse(makeApiError(400,"invalid_seeds","validation","seed must be integer","seed")); }
    if (auto* v = bodyDoc.find("task_count")) { if (auto i=v->asInteger()) taskCount=(int)*i; else return errorResponse(makeApiError(400,"invalid_task_count","validation","task_count must be integer","task_count")); }
    if (auto* v = bodyDoc.find("utilization_target")) {
        if (v->isNull()) util=-1.0;
        else if (auto n=v->asNumber()) util=*n;
        else if (auto i=v->asInteger()) util=(double)*i;
        else return errorResponse(makeApiError(400,"invalid_utilization_target","validation","utilization_target must be number","utilization_target"));
    }
    // Validate scheduler/profile existence quickly
    if (!ahs::benchmark::findProfile(profile)) {
        return errorResponse(makeApiError(400,"invalid_profile","validation","Unknown profile: "+profile,"profile"));
    }
    {
        std::string id2 = ahs::app::apiSchedulerId(scheduler);
        std::vector<std::string> allowed = {"lowestid","fcfs","sjf","priority","rr","rr4","edf","rm","adaptive","hybrid","gedf","g-edf","global-edf","phase13","phase14","phase15","phase16","phase17"};
        bool ok=false;
        for (auto& a: allowed) if (a==scheduler || a==id2) ok=true;
        if (!ok) return errorResponse(makeApiError(400,"invalid_scheduler","validation","Unknown scheduler: "+scheduler,"scheduler"));
    }
    if (cores < 1) return errorResponse(makeApiError(400,"core_count_too_small","validation","Core count must be at least 1","cores"));
    if (cores > (int)ahs::kMaxSimulatedCores) return errorResponse(makeApiError(400,"core_count_too_large","validation","Core count must not exceed " + std::to_string(ahs::kMaxSimulatedCores),"cores"));
    if (taskCount < 1 || taskCount > 100) return errorResponse(makeApiError(400,"invalid_task_count","validation","task_count must be between 1 and 100","task_count"));
    if (util != -1.0 && !(util > 0.0)) {
        return errorResponse(makeApiError(400, "invalid_utilization_target", "validation",
            "utilization_target must be positive or null", "utilization_target"));
    }
    if (util > 100.0) return errorResponse(makeApiError(400,"utilization_target_too_large","validation","utilization_target must not exceed 100","utilization_target"));
    // Run reproducibility verification using BenchmarkReproducibility::verify
    ahs::benchmark::BenchmarkConfig cfg;
    cfg.profiles = {profile};
    cfg.schedulers = {scheduler};
    cfg.cores = {cores};
    cfg.seeds = {seed};
    cfg.taskCount = taskCount;
    cfg.utilizationTarget = util;
    cfg.repetitions = 1;
    cfg.benchmarkId = id;
    auto report = ahs::benchmark::BenchmarkReproducibility::verify(cfg, profile, scheduler, cores, seed);
    JsonValue doc = JsonValue::makeObject();
    doc.put("benchmark_id", JsonValue::makeString(id));
    doc.put("profile", JsonValue::makeString(profile));
    doc.put("scheduler", JsonValue::makeString(scheduler));
    doc.put("cores", JsonValue::makeInteger(cores));
    doc.put("seed", JsonValue::makeInteger(seed));
    doc.put("workload_identical", JsonValue::makeString(report.workloadIdentical));
    doc.put("engine_deterministic", JsonValue::makeString(report.engineDeterministic));
    doc.put("overall", JsonValue::makeString(report.overall));
    doc.put("passed", JsonValue::makeBoolean(report.passed));
    doc.put("details", JsonValue::makeString(report.details));
    doc.put("workload_hash_1", JsonValue::makeString(report.workloadHash1));
    doc.put("workload_hash_2", JsonValue::makeString(report.workloadHash2));
    doc.put("metrics_hash_1", JsonValue::makeString(report.metricsHash1));
    doc.put("metrics_hash_2", JsonValue::makeString(report.metricsHash2));
    HttpResponse response;
    response.status = report.passed ? 200 : 500;
    response.headers["Content-Type"] = kJsonContentType;
    response.body = doc.serialize() + "\n";
    return response;
}

HttpResponse ApiController::handleBenchmarkCreate(const HttpRequest& request) const {
    const auto ct = request.headers.find("content-type");
    if (ct == request.headers.end() || mediaTypeOf(ct->second) != "application/json") {
        return errorResponse(makeApiError(415, "unsupported_media_type", "http", "The request Content-Type must be 'application/json'.", ""));
    }
    JsonValue doc;
    JsonParseError parseError;
    if (!parseJson(request.body, doc, parseError)) {
        return errorResponse(makeApiError(400, "malformed_json", "request", "Invalid JSON at line " + std::to_string(parseError.line) + ", column " + std::to_string(parseError.column) + ": " + parseError.message + ".", ""));
    }
    ApiError err;
    auto cfgOpt = benchmarkMapper_.map(doc, err);
    if (!cfgOpt.has_value()) {
        return errorResponse(err);
    }
    ahs::benchmark::BenchmarkConfig cfg = *cfgOpt;
    if (benchmarkStore_.exists(cfg.effectiveBenchmarkId())) {
        return errorResponse(makeApiError(409, "duplicate_benchmark_id", "validation",
                                           "A benchmark with id '" + cfg.effectiveBenchmarkId() + "' already exists.",
                                           "benchmark_id"));
    }
    // Execute via real engine
    std::string runError;
    ahs::benchmark::BenchmarkDataset dataset = ahs::benchmark::BenchmarkRunner::run(cfg, runError);
    if (!runError.empty()) {
        return errorResponse(makeApiError(500, "benchmark_failed", "internal", runError, ""));
    }
    // Persist
    std::string persistError;
    if (!benchmarkStore_.store(dataset, persistError)) {
        return errorResponse(makeApiError(500, "persistence_failed", "persistence", persistError, ""));
    }
    // Validate after persistence (stale/corruption detection)
    auto issues = ahs::benchmark::BenchmarkValidator::validateDataset(dataset);
    // Not failing on issues, but including them; however if corrupted, we would have error.
    // Build success response via mapper
    JsonValue outDoc = benchmarkResponder_.mapDataset(dataset);
    // Add validation issues if any (should be empty for valid)
    if (!issues.empty()) {
        JsonValue issuesArr = JsonValue::makeArray();
        for (auto& iss: issues) issuesArr.push(JsonValue::makeString(iss));
        outDoc.put("validation_issues", issuesArr);
    }
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = kJsonContentType;
    response.body = outDoc.serialize() + "\n";
    return response;
}

// Phase 24: reproducibility handlers

bool ApiController::isExperimentIdValid(const std::string& id) const {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id) {
        bool ok = (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_';
        if (!ok) return false;
    }
    if (id.find("..") != std::string::npos) return false;
    return true;
}

HttpResponse ApiController::handleVersion(const HttpRequest& request) const {
    (void)request;
    auto sw = ahs::reproducibility::SoftwareIdentity::current();
    JsonValue doc = JsonValue::makeObject();
    doc.put("projectVersion", JsonValue::makeString(sw.projectVersion));
    doc.put("gitCommit", JsonValue::makeString(sw.gitCommit));
    doc.put("buildType", JsonValue::makeString(sw.buildType));
    doc.put("compiler", JsonValue::makeString(sw.compiler));
    doc.put("cppStandard", JsonValue::makeString(sw.cppStandard));
    doc.put("os", JsonValue::makeString(sw.os));
    doc.put("buildTimestamp", JsonValue::makeString(sw.buildTimestamp));
    doc.put("schemaVersion", JsonValue::makeInteger(ahs::reproducibility::kManifestSchemaVersion));
    doc.put("apiVersion", JsonValue::makeString("24"));
    HttpResponse resp;
    resp.status = 200;
    resp.headers["Content-Type"] = kJsonContentType;
    resp.body = doc.serialize() + "\n";
    return resp;
}

HttpResponse ApiController::handleExperimentList(const HttpRequest& request) const {
    (void)request;
    auto ids = experimentStore_.listIds();
    JsonValue doc = JsonValue::makeObject();
    JsonValue arr = JsonValue::makeArray();
    for (auto& id : ids) arr.push(JsonValue::makeString(id));
    doc.put("experiments", arr);
    doc.put("count", JsonValue::makeInteger((long long)ids.size()));
    HttpResponse resp;
    resp.status = 200;
    resp.headers["Content-Type"] = kJsonContentType;
    resp.body = doc.serialize() + "\n";
    return resp;
}

HttpResponse ApiController::handleExperimentGet(const HttpRequest& request, const std::string& id) const {
    (void)request;
    if (!experimentStore_.exists(id)) {
        return errorResponse(makeApiError(404, "not_found", "http", "Experiment '" + id + "' not found.", "experimentId"));
    }
    if (experimentStore_.isCorrupted(id)) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "The stored experiment is corrupted.", "experimentId"));
    }
    std::string details;
    if (experimentStore_.isStale(id, details)) {
        return errorResponse(makeApiError(500, "stale_result", "persistence", "The stored experiment is stale: " + details, "experimentId"));
    }
    // Return the stored result.json (Phase18) for backward compatibility, but also include manifest info via header
    auto resultJson = experimentStore_.loadResultJson(id);
    if (!resultJson.has_value()) {
        return errorResponse(makeApiError(404, "not_found", "http", "Experiment result not found.", "experimentId"));
    }
    HttpResponse resp;
    resp.status = 200;
    resp.headers["Content-Type"] = kJsonContentType;
    resp.body = *resultJson;
    if (!resp.body.empty() && resp.body.back() != '\n') resp.body.push_back('\n');
    // Add reproducibility headers
    auto manifestOpt = experimentStore_.loadManifest(id);
    if (manifestOpt.has_value()) {
        resp.headers["X-Experiment-Id"] = manifestOpt->identity.experimentId;
        resp.headers["X-Config-Hash"] = manifestOpt->identity.configHash;
        resp.headers["X-Result-Hash"] = manifestOpt->resultHash;
    }
    return resp;
}

HttpResponse ApiController::handleExperimentManifest(const HttpRequest& request, const std::string& id) const {
    (void)request;
    if (!experimentStore_.exists(id)) {
        return errorResponse(makeApiError(404, "not_found", "http", "Experiment '" + id + "' not found.", "experimentId"));
    }
    if (experimentStore_.isCorrupted(id)) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "The stored experiment is corrupted.", "experimentId"));
    }
    std::string details;
    if (experimentStore_.isStale(id, details)) {
        return errorResponse(makeApiError(500, "stale_result", "persistence", "The stored experiment is stale: " + details, "experimentId"));
    }
    auto manifestJson = experimentStore_.loadManifestJson(id);
    if (!manifestJson.has_value()) {
        return errorResponse(makeApiError(404, "not_found", "http", "Experiment manifest not found.", "experimentId"));
    }
    HttpResponse resp;
    resp.status = 200;
    resp.headers["Content-Type"] = kJsonContentType;
    resp.body = *manifestJson;
    if (!resp.body.empty() && resp.body.back() != '\n') resp.body.push_back('\n');
    return resp;
}

HttpResponse ApiController::handleExperimentRequest(const HttpRequest& request, const std::string& id) const {
    (void)request;
    if (!experimentStore_.exists(id)) {
        return errorResponse(makeApiError(404, "not_found", "http", "Experiment '" + id + "' not found.", "experimentId"));
    }
    if (experimentStore_.isCorrupted(id)) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "The stored experiment is corrupted.", "experimentId"));
    }
    auto reqJson = experimentStore_.loadRequestJson(id);
    if (!reqJson.has_value()) {
        return errorResponse(makeApiError(404, "not_found", "http", "Experiment request not found.", "experimentId"));
    }
    HttpResponse resp;
    resp.status = 200;
    resp.headers["Content-Type"] = kJsonContentType;
    resp.body = *reqJson;
    if (!resp.body.empty() && resp.body.back() != '\n') resp.body.push_back('\n');
    return resp;
}

HttpResponse ApiController::handleExperimentResult(const HttpRequest& request, const std::string& id) const {
    return handleExperimentGet(request, id);
}

HttpResponse ApiController::handleExperimentReplay(const HttpRequest& request, const std::string& id) const {
    (void)request;
    if (!experimentStore_.exists(id)) {
        return errorResponse(makeApiError(404, "not_found", "http", "Experiment '" + id + "' not found.", "experimentId"));
    }
    if (experimentStore_.isCorrupted(id)) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "The stored experiment is corrupted.", "experimentId"));
    }
    std::string details;
    if (experimentStore_.isStale(id, details)) {
        return errorResponse(makeApiError(500, "stale_result", "persistence", "The stored experiment is stale: " + details, "experimentId"));
    }
    const auto original = experimentStore_.loadManifest(id);
    if (!original) {
        return errorResponse(makeApiError(404, "not_found", "persistence",
                                           "Experiment manifest not found.", "experimentId"));
    }
    auto replayRes = ahs::reproducibility::ReplayService::replay(*original, experimentStore_);
    JsonValue doc = JsonValue::makeObject();
    doc.put("experimentId", JsonValue::makeString(id));
    doc.put("success", JsonValue::makeBoolean(replayRes.success));
    doc.put("identical", JsonValue::makeBoolean(replayRes.identical));
    doc.put("diff", JsonValue::makeString(replayRes.diff));
    if (!replayRes.error.empty()) doc.put("error", JsonValue::makeString(replayRes.error));
    doc.put("originalResultHash", JsonValue::makeString(original->resultHash));
    doc.put("replayedResultHash", JsonValue::makeString(replayRes.replayedManifest.resultHash));
    // Add validation
    JsonValue valArr = JsonValue::makeArray();
    for (auto& e : replayRes.validation.errors) valArr.push(JsonValue::makeString(e));
    doc.put("validationErrors", valArr);
    doc.put("validated", JsonValue::makeBoolean(replayRes.validation.valid));
    HttpResponse resp;
    resp.status = replayRes.success && replayRes.identical ? 200 : 500;
    // For research integrity, we return 200 with identical flag, not 500 for mismatch? But spec says replay should indicate whether identical.
    // We'll return 200 always with the report, so client can inspect identical.
    resp.status = 200;
    resp.headers["Content-Type"] = kJsonContentType;
    resp.body = doc.serialize() + "\n";
    return resp;
}

HttpResponse ApiController::handleExperimentValidate(const HttpRequest& request) const {
    const auto ct = request.headers.find("content-type");
    if (ct == request.headers.end() || mediaTypeOf(ct->second) != "application/json") {
        return errorResponse(makeApiError(415, "unsupported_media_type", "http", "The request Content-Type must be 'application/json'.", ""));
    }
    JsonValue doc;
    JsonParseError pe;
    if (!parseJson(request.body, doc, pe)) {
        return errorResponse(makeApiError(400, "malformed_json", "request", "Invalid JSON at line " + std::to_string(pe.line) + ", column " + std::to_string(pe.column) + ": " + pe.message + ".", ""));
    }
    JsonValue respDoc = JsonValue::makeObject();
    JsonValue errs = JsonValue::makeArray();
    auto issue = [&](const char* message) {
        errs.push(JsonValue::makeString(message));
    };

    const auto* schema = doc.find("schema");
    if (!schema || schema->asInteger() != 1) {
        issue("schema version must be 1");
    }
    for (const char* field : {"program", "scheduler"}) {
        const auto* value = doc.find(field);
        if (!value || !value->asString() || value->asString()->empty()) {
            errs.push(JsonValue::makeString(std::string("missing or empty '") + field + "' field"));
        }
    }

    const auto* workload = doc.find("workload");
    const auto* tasks = workload ? workload->find("tasks") : nullptr;
    const auto* taskCount = workload ? workload->find("task_count") : nullptr;
    if (!tasks || !tasks->isArray() || !taskCount ||
        taskCount->asInteger() != static_cast<long long>(tasks->size())) {
        issue("workload task_count must match the tasks array");
    }

    const auto* coreCount = doc.find("core_count");
    const auto cores = coreCount ? coreCount->asInteger().value_or(0) : 0;
    if (cores < 1 || cores > static_cast<long long>(ahs::kMaxSimulatedCores)) {
        issue("core_count is out of range");
    }

    const auto* execution = doc.find("execution");
    const auto* skipped = execution ? execution->find("skipped") : nullptr;
    if (!execution || !execution->isObject() || !skipped || !skipped->asBoolean()) {
        issue("execution must contain a boolean skipped flag");
    } else if (*skipped->asBoolean()) {
        const auto* reason = execution->find("reason");
        if (!reason || !reason->asString() || reason->asString()->empty()) {
            issue("skipped execution must have a reason");
        }
    } else {
        const auto readTime = [&](const char* field) {
            const auto* value = execution->find(field);
            return value ? value->asInteger().value_or(-1) : -1;
        };
        const auto busy = readTime("cpu_busy_time");
        const auto idle = readTime("cpu_idle_time");
        const auto total = readTime("total_time");
        constexpr auto maxTime = std::numeric_limits<int>::max();
        if (busy < 0 || idle < 0 || total < 0 || busy > maxTime || idle > maxTime || total > maxTime) {
            issue("execution times must be non-negative integers in the supported range");
        } else if (cores >= 1 && cores <= static_cast<long long>(ahs::kMaxSimulatedCores) &&
                   busy + idle != total * cores) {
            issue("execution totals inconsistent: busy + idle must equal total_time * core_count");
        }
    }
    const bool docValid = errs.size() == 0;
    respDoc.put("valid", JsonValue::makeBoolean(docValid));
    respDoc.put("errors", errs);
    respDoc.put("crossValidation", JsonValue::makeString("structural_checks_performed"));
    HttpResponse resp;
    resp.status = 200;
    resp.headers["Content-Type"] = kJsonContentType;
    resp.body = respDoc.serialize() + "\n";
    return resp;
}

} // namespace api
} // namespace ahs
