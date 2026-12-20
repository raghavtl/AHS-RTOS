#include "ApiController.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../application/SchedulerNames.h"
#include "../application/ExperimentValidator.h"
#include "../application/adapters/WorkloadAdapter.h"
#include "../application/adapters/SchedulerAdapter.h"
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

bool publicMode() {
    const char* value = std::getenv("AHS_PUBLIC_MODE");
    return value && std::string_view(value) == "1";
}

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

HttpResponse dispatchCheckpoint(const JsonValue& document, const RequestMapper& mapper) {
    const auto invalid = [](const std::string& message) {
        return errorResponse(makeApiError(400, "invalid_dispatch", "validation", message, ""));
    };
    const auto* request = document.find("request");
    const auto* ready = document.find("ready");
    const auto* core = document.find("worker");
    if (!request || !ready || !ready->asArray() || ready->size() == 0 || ready->size() > 128 ||
        !core || !core->asInteger() || *core->asInteger() < 0) {
        return invalid("Supply a request, worker index and nonempty ready queue.");
    }
    ApiError error;
    const auto model = mapper.map(*request, error);
    if (!model) return errorResponse(error);
    if (model->workload.file || model->workload.tasks.size() > 128 ||
        static_cast<std::size_t>(*core->asInteger()) >= model->coreCount ||
        !app::ExperimentValidator{}.validate(*model).valid) {
        return invalid("Dispatch requires a valid bounded inline workload and worker index.");
    }
    auto loaded = app::WorkloadAdapter{}.fromTasks(model->workload.tasks);
    if (loaded.failed) return invalid("Unable to load the dispatch workload.");
    auto plan = app::SchedulerAdapter{}.build(loaded.workload, *model);
    if (!plan.scheduler) return invalid("Policy could not dispatch this workload.");
    const auto index = static_cast<std::size_t>(*core->asInteger());
    std::vector<Task> tasks;
    std::set<int> seen;
    tasks.reserve(ready->size());
    for (const auto& entry : *ready->asArray()) {
        const auto id = entry.find("id");
        const auto remaining = entry.find("remaining");
        const auto ioRemaining = entry.find("io_remaining");
        const auto since = entry.find("ready_time");
        if (!id || !id->asInteger() || !remaining || !remaining->asInteger() ||
            *id->asInteger() <= 0 || *id->asInteger() > std::numeric_limits<int>::max() ||
            *remaining->asInteger() <= 0 || *remaining->asInteger() > 1000000 ||
            (ioRemaining && (!ioRemaining->asInteger() || *ioRemaining->asInteger() < 0 ||
                             *ioRemaining->asInteger() > 1000000)) ||
            !since || !since->asInteger() || *since->asInteger() < 0 ||
            *since->asInteger() > std::numeric_limits<int>::max()) {
            return invalid("A ready entry must include id, remaining and ready_time.");
        }
        const int identifier = static_cast<int>(*id->asInteger());
        const auto source = std::find_if(loaded.workload.begin(), loaded.workload.end(),
            [identifier](const Task& task) { return task.getId() == identifier; });
        if (source == loaded.workload.end() || !seen.insert(identifier).second ||
            *since->asInteger() < source->getArrivalTime()) {
            return invalid("Ready entries must refer to unique released tasks.");
        }
        Task task(identifier, source->getArrivalTime(), source->getPriority(), source->getDeadline(),
                  source->getPeriod(), source->getWcet(), source->getCriticality());
        task.addPhase(PhaseType::CPU, static_cast<int>(*remaining->asInteger()));
        if (ioRemaining && *ioRemaining->asInteger() > 0) {
            task.addPhase(PhaseType::IO, static_cast<int>(*ioRemaining->asInteger()));
        }
        task.setState(TaskState::READY);
        task.setReadyTime(static_cast<int>(*since->asInteger()));
        tasks.push_back(std::move(task));
    }
    std::vector<const Task*> eligible;
    for (const auto& task : tasks) {
        eligible.push_back(&task);
        plan.scheduler->onTaskReady(&task);
    }
    const Task* selected = plan.scheduler->selectNextTaskForCore(eligible, index);
    if (!selected) return invalid("The policy did not select an eligible task.");
    if (const auto* active = document.find("running")) {
        const auto id = active->asInteger();
        const auto running = std::find_if(eligible.begin(), eligible.end(),
            [id](const Task* task) { return id && task->getId() == *id; });
        if (running == eligible.end()) return invalid("The running task must appear in the ready snapshot.");
        const auto currentRank = plan.scheduler->preemptionRank(**running, index);
        const auto selectedRank = plan.scheduler->preemptionRank(*selected, index);
        // The engine keeps the running task on equal or inapplicable ranks.
        if (!currentRank || !selectedRank || *selectedRank >= *currentRank) selected = *running;
    }
    // The selected task remains READY and participates in the dynamic median.
    const int quantum = plan.scheduler->dispatchQuantum(index, eligible);
    auto result = JsonValue::makeObject();
    result.put("task", JsonValue::makeInteger(selected->getId()));
    result.put("quantum", JsonValue::makeInteger(quantum));
    const auto dispatchPolicy = plan.scheduler->activeDispatchPolicy(index);
    result.put("effective_policy", JsonValue::makeString(
        dispatchPolicy.empty() ? plan.scheduler->policyNameForCore(index) : dispatchPolicy));
    result.put("checkpoint_preemption",
               JsonValue::makeBoolean(plan.scheduler->preemptionRank(*selected, index).has_value()));
    HttpResponse response;
    response.status = 200;
    response.headers["Content-Type"] = kJsonContentType;
    response.body = result.serialize();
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
            request.target == "/workloads/classify" || request.target == "/schedulers/dispatch") {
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
            request.target == "/workloads/classify" || request.target == "/schedulers/dispatch") {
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
                // Validate stored experiment by id: alternative path, but we handle via GET? For now return 405
                return methodNotAllowed("GET");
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
            request.target == "/workloads/classify" || request.target == "/schedulers/dispatch") {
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

    if (request.target == "/schedulers/dispatch") return dispatchCheckpoint(document, mapper_);

    ApiError error;
    const auto* workload = document.find("workload");
    if (publicMode() && workload && workload->find("file")) {
        return errorResponse(makeApiError(400, "server_file_disabled", "validation",
            "Submit inline tasks in public mode.", "workload.file"));
    }
    const auto requestModel = mapper_.map(document, error);
    if (!requestModel.has_value()) {
        return errorResponse(error);
    }

    const bool classifyOnly = request.target == "/workloads/classify";
    const ahs::app::ExperimentResult result = service_.run(*requestModel, classifyOnly);
    if (classifyOnly || request.target == "/comparisons/run") {
        return responses_.map(result, "");
    }
    // Only successful experiments consume an identity; failed runs map
    // through the error envelope without one.
    const std::string sequentialId =
        result.status == ahs::app::ExperimentResult::Status::SUCCESS
            ? nextExperimentId()
            : std::string();
    if (result.status == ahs::app::ExperimentResult::Status::SUCCESS && sequentialId.empty()) {
        return errorResponse(makeApiError(500, "experiment_storage_failed", "internal",
            "The experiment could not be saved.", ""));
    }
    HttpResponse response = responses_.map(result, sequentialId);
    // Phase 24: persist successful experiments with reproducibility manifest
    if (result.status == ahs::app::ExperimentResult::Status::SUCCESS && result.workloadSnapshot) {
        ahs::reproducibility::SoftwareIdentity sw = ahs::reproducibility::SoftwareIdentity::current();
        ahs::reproducibility::ExperimentIdentity det =
            ahs::reproducibility::ExperimentIdentityGenerator::generate(*requestModel, *result.workloadSnapshot, sw);
        ahs::reproducibility::ExperimentManifest manifest =
            ahs::reproducibility::ManifestBuilder::build(*requestModel, result, det, sw);
        // Use sequential id for API retrieval (deterministic hashes remain in manifest)
        manifest.identity.experimentId = sequentialId;
        // Validate independently
        auto validation = ahs::validation::ExperimentValidator::validate(*requestModel, *result.workloadSnapshot, result);
        manifest.validated = validation.valid;
        manifest.validationErrors = validation.errors;
        // Prepare JSON for storage
        std::string requestJson = document.serialize();
        std::string resultJson = response.body;
        std::string storeError;
        if (!manifest.validated) {
            return errorResponse(makeApiError(500, "result_validation_failed", "internal",
                "The simulated result failed the storage invariants.", ""));
        }
        if (!experimentStore_.storeManifest(manifest, requestJson, resultJson, storeError)) {
            return errorResponse(makeApiError(500, "experiment_storage_failed", "internal",
                "The experiment could not be saved.", ""));
        } else {
            response.headers["X-Experiment-Id"] = sequentialId;
            response.headers["X-Config-Hash"] = det.configHash;
            response.headers["X-Workload-Hash"] = det.workloadHash;
            response.headers["X-Result-Hash"] = manifest.resultHash;
            response.headers["X-Software-Version"] = sw.projectVersion;
            response.headers["X-Git-Commit"] = sw.gitCommit;
            response.headers["X-Schema-Version"] = std::to_string(ahs::reproducibility::kManifestSchemaVersion);
        }
    }
    return response;
}

std::string ApiController::nextExperimentId() const {
    std::error_code error;
    std::filesystem::create_directories(experimentStore_.baseDir(), error);
    if (error) return {};
    for (;;) {
        const std::string number = std::to_string(experimentCounter_++);
        const std::string id = "EXP-" + std::string(number.size() < 3 ? 3 - number.size() : 0, '0') + number;
        // Directory creation reserves the ID even when local API processes
        // share a store. The manifest publishes the completed record.
        if (std::filesystem::create_directory(experimentStore_.pathFor(id), error)) return id;
        if (error && error != std::errc::file_exists) return {};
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
    if (!benchmarkStore_.exists(id)) {
        return errorResponse(makeApiError(404, "not_found", "http", "Benchmark not found.", "benchmark_id"));
    }
    JsonValue selector = JsonValue::makeObject();
    if (!request.body.empty()) {
        const auto ct = request.headers.find("content-type");
        if (ct != request.headers.end() && mediaTypeOf(ct->second) != "application/json") {
            return errorResponse(makeApiError(415, "unsupported_media_type", "http", "Expected application/json.", ""));
        }
        JsonParseError error;
        if (!parseJson(request.body, selector, error) || !selector.isObject()) {
            return errorResponse(makeApiError(400, "invalid_request", "validation", "Expected a JSON object.", ""));
        }
    }
    for (const auto& key : selector.keys()) {
        const auto& value = *selector.find(key);
        const bool stringKey = key == "profile" || key == "scheduler";
        const bool intKey = key == "cores" || key == "seed" || key == "repetition" || key == "task_count";
        if (!stringKey && !intKey) {
            return errorResponse(makeApiError(400, "unknown_field", "validation", "Unknown replay selector: " + key, key));
        }
        const auto integer = value.asInteger();
        if ((stringKey && !value.asString()) || (intKey && (!integer || !std::in_range<int>(*integer)))) {
            return errorResponse(makeApiError(400, "invalid_selector", "validation", "Invalid replay selector: " + key, key));
        }
    }
    const auto text = benchmarkStore_.loadRaw(id);
    JsonValue raw;
    JsonParseError error;
    if (!text || !parseJson(*text, raw, error) || !raw.isArray()) {
        return errorResponse(makeApiError(500, "corrupted_result", "persistence", "Saved benchmark cells could not be loaded.", "benchmark_id"));
    }
    const JsonValue* chosen = nullptr;
    for (const auto& cell : *raw.asArray()) {
        bool matches = true;
        for (const auto& key : selector.keys()) {
            const auto* saved = cell.find(key == "task_count" ? "taskCount" : key);
            const auto& requested = *selector.find(key);
            if (key == "scheduler" && saved && saved->asString()) {
                matches = app::benchmarkSchedulerId(*saved->asString()) == app::benchmarkSchedulerId(*requested.asString());
            } else {
                matches = saved && saved->serialize() == requested.serialize();
            }
            if (!matches) break;
        }
        if (!matches) continue;
        if (chosen) {
            return errorResponse(makeApiError(400, "ambiguous_cell", "validation", "Select a specific benchmark cell, including its repetition.", "repetition"));
        }
        chosen = &cell;
        if (selector.keys().empty()) break; // Preserve the default of the first saved cell.
    }
    if (!chosen) {
        return errorResponse(makeApiError(404, "cell_not_found", "validation", "No saved benchmark cell matches the selectors.", "benchmark_id"));
    }
    const auto report = benchmark::BenchmarkReproducibility::replaySaved(*chosen);
    JsonValue doc = JsonValue::makeObject();
    doc.put("verification", JsonValue::makeString("saved_cell_replay"));
    doc.put("benchmark_id", JsonValue::makeString(id));
    for (const char* key : {"profile", "scheduler", "cores", "seed", "repetition"}) {
        if (const auto* value = chosen->find(key)) doc.put(key, *value);
    }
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
    if (publicMode() && cfg.totalRuns() > 128) {
        return errorResponse(makeApiError(400, "benchmark_limit_exceeded", "validation",
            "Public mode allows at most 128 runs per benchmark request.", ""));
    }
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
    doc.put("sourceFingerprint", JsonValue::makeString(sw.sourceFingerprint));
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
    auto replayRes = ahs::reproducibility::ReplayService::replay(id, experimentStore_);
    JsonValue doc = JsonValue::makeObject();
    doc.put("experimentId", JsonValue::makeString(id));
    doc.put("success", JsonValue::makeBoolean(replayRes.success));
    doc.put("identical", JsonValue::makeBoolean(replayRes.identical));
    doc.put("diff", JsonValue::makeString(replayRes.diff));
    if (!replayRes.error.empty()) doc.put("error", JsonValue::makeString(replayRes.error));
    // Include replayed manifest resultHash for comparison
    doc.put("originalResultHash", JsonValue::makeString(replayRes.originalResultHash));
    doc.put("replayedResultHash", JsonValue::makeString(replayRes.replayedManifest.resultHash));
    doc.put("orderedTraceVerified", JsonValue::makeBoolean(replayRes.orderedTraceVerified));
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
    const auto validation = validation::ExperimentValidator::validateDocument(doc);
    for (const auto& error : validation.errors) errs.push(JsonValue::makeString(error));
    bool valid = validation.valid;
    const char* level = "structural_checks_performed";
    if (valid && doc.find("experiment_id") && doc.find("execution")) {
        level = "engine_rerun_performed";
        const auto* mode = doc.find("mode");
        const auto* cores = doc.find("core_count");
        const auto* workload = doc.find("workload");
        const auto* tasks = workload ? workload->find("tasks") : nullptr;
        if (mode && mode->asString() && cores && tasks && tasks->isArray()) {
            auto inputs = JsonValue::makeArray();
            for (const auto& task : *tasks->asArray()) {
                auto input = JsonValue::makeObject();
                for (const auto* field : {"id", "arrival", "priority", "deadline", "period",
                                         "wcet", "criticality", "phases"}) {
                    if (const auto* value = task.find(field)) input.put(field, *value);
                }
                inputs.push(std::move(input));
            }
            auto source = JsonValue::makeObject();
            source.put("tasks", std::move(inputs));
            auto payload = JsonValue::makeObject();
            payload.put("scheduler", *mode);
            payload.put("cores", *cores);
            payload.put("workload", std::move(source));
            if (*mode->asString() == "rr") {
                if (const auto* quantum = doc.find("quantum")) payload.put("quantum", *quantum);
            }
            ApiError error;
            const auto mapped = mapper_.map(payload, error);
            JsonValue expected;
            if (mapped) {
                const auto rerun = responses_.map(service_.run(*mapped), "");
                if (rerun.status == 200 && !parseJson(rerun.body, expected, pe)) {
                    expected = JsonValue::makeObject();
                }
            }
            for (const auto* field : {"mode", "scheduler", "core_count", "quantum",
                                     "workload", "analysis", "execution"}) {
                const auto* recorded = doc.find(field);
                const auto* calculated = expected.find(field);
                if ((recorded == nullptr) != (calculated == nullptr) ||
                    (recorded && recorded->serialize() != calculated->serialize())) {
                    valid = false;
                    errs.push(JsonValue::makeString(std::string(field) +
                        " differs from the current engine rerun"));
                }
            }
        } else {
            valid = false;
            errs.push(JsonValue::makeString("recorded experiment has no reconstructable input"));
        }
    }
    respDoc.put("valid", JsonValue::makeBoolean(valid));
    respDoc.put("errors", errs);
    respDoc.put("crossValidation", JsonValue::makeString(level));
    HttpResponse resp;
    resp.status = 200;
    resp.headers["Content-Type"] = kJsonContentType;
    resp.body = respDoc.serialize() + "\n";
    return resp;
}

} // namespace api
} // namespace ahs
