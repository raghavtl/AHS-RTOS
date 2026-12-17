/*
 * AHS-RTOS Phase 22 terminal control interface (ahsctl).
 *
 * ahsctl is the OPERATOR view of the same authoritative execution the Phase
 * 21 dashboard visualizes. It contains NO engine logic and NO scheduler
 * logic: every experiment, classification, analysis and trace is produced
 * by the AHS-RTOS engine through the Phase 20 REST API.
 *
 * Responsibilities:
 *   - stage task definitions / experiment requests (the engine accepts
 *     tasks only at experiment creation, so "task create" stages a task
 *     into the operator's session request which is submitted when the
 *     experiment runs);
 *   - run experiments through POST /experiments;
 *   - render concise operator-level diagnostics from the authoritative
 *     Phase 18 JSON document (per-core metrics, queue statistics, recorded
 *     trace events, replay of the recorded sequence);
 *   - compare schedulers deterministically with the SAME weighted
 *     scoring the dashboard uses (presentation-level aggregation of
 *     authoritative results only).
 *
 * The engine executes synchronously as a batch; there is no live RUNNING
 * window the API can expose, so ahsctl reports the completed state and the
 * authoritative per-core/queue/event data. "Stop" is not implemented
 * because the engine has no cancellation facility.
 *
 * Exit codes:
 *   0  success
 *   1  usage / state error
 *   2  API transport or error-envelope failure
 *   3  staged request rejected by the API validation or client-side rule
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "src/api/SocketPlatform.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "report.h"
#include "benchmark.h"
#include "src/api/ApiJson.h"
#include "src/reproducibility/SoftwareIdentity.h"
#include "src/reproducibility/ExperimentStore.h"
#include "src/reproducibility/ReplayService.h"
#include "src/validation/ExperimentValidator.h"
#include "util.h"

namespace {
using namespace ctl;

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------

const char* kDefaultApiUrl = "http://127.0.0.1:8080";

std::string normalizeUrl(std::string url) {
    while (!url.empty() && (url.back() == '/' || url.back() == '\\')) {
        url.pop_back();
    }
    return url;
}

bool applyApiUrl(const std::string& url, Config& config) {
    const std::string normalized = normalizeUrl(url);
    const std::string prefix = "http://";
    if (!normalized.starts_with(prefix)) return false;
    const std::string rest = normalized.substr(prefix.size());
    if (rest.empty()) {
        return false;
    }
    const std::size_t slash = rest.find('/');
    const std::string authority =
        slash == std::string::npos ? rest : rest.substr(0, slash);
    if (authority.empty() || slash != std::string::npos) return false;
    if (authority.find(':') == std::string::npos) {
        config.host = authority;
        config.port = 8080;
        return !config.host.empty();
    }
    const std::size_t colon = authority.rfind(':');
    config.host = authority.substr(0, colon);
    if (config.host.empty()) return false;
    try {
        const auto port = authority.substr(colon + 1);
        std::size_t consumed = 0;
        const int parsed = std::stoi(port, &consumed);
        if (consumed != port.size() || parsed < 1 || parsed > 65535) {
            return false;
        }
        config.port = static_cast<std::uint16_t>(parsed);
    } catch (...) {
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Raw HTTP client (WinSock2, same stack the Phase 20 server uses)
// ---------------------------------------------------------------------------

struct HttpResult {
    int status = 0;
    std::string body;
    std::string error;
    bool connected = false;
};

class HttpClient {
public:
    explicit HttpClient(const Config& config) : config_(config) {}

    // GET /health
    HttpResult getHealth() { return roundTrip("GET", "/health", ""); }

    HttpResult classifyWorkload(const std::string& jsonBody) {
        return roundTrip("POST", "/workloads/classify", jsonBody);
    }

    // POST /experiments with a JSON body
    HttpResult compareRun(const std::string& jsonBody) {
        return roundTrip("POST", "/comparisons/run", jsonBody);
    }

    HttpResult postExperiment(const std::string& jsonBody) {
        return roundTrip("POST", "/experiments", jsonBody);
    }

    HttpResult getExperimentList() { return roundTrip("GET", "/experiments/list", ""); }

    HttpResult getExperiment(const std::string& id, const std::string& suffix = "") {
        return roundTrip("GET", "/experiments/" + id + suffix, "");
    }

    HttpResult validateExperiment(const std::string& jsonBody) {
        return roundTrip("POST", "/experiments/validate", jsonBody);
    }

    HttpResult replayExperiment(const std::string& id) {
        return roundTrip("POST", "/experiments/" + id + "/replay", "{}");
    }

private:
    HttpResult roundTrip(const std::string& method, const std::string& path,
                         const std::string& body) {
        HttpResult result;

        if (ahs::net::initialize() != 0) {
            result.error = "winsock initialization failed";
            return result;
        }

        const ahs::net::Socket sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock == ahs::net::invalidSocket) {
            result.error = "socket creation failed";
            ahs::net::cleanup();
            return result;
        }

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(config_.port);
        if (inet_pton(AF_INET, config_.host.c_str(), &address.sin_addr) != 1) {
            const hostent* host = gethostbyname(config_.host.c_str());
            if (host == nullptr || host->h_addr_list[0] == nullptr) {
                ahs::net::closeSocket(sock);
                ahs::net::cleanup();
                result.error = "cannot resolve host '" + config_.host + "'";
                return result;
            }
            std::memcpy(&address.sin_addr, host->h_addr_list[0],
                        sizeof(address.sin_addr));
        }

        if (connect(sock, reinterpret_cast<sockaddr*>(&address),
                    sizeof(address)) == ahs::net::socketError) {
            result.error = "connection refused by " + config_.host + ":" +
                           std::to_string(config_.port) +
                           " (is the AHS-RTOS-API server running?)";
            ahs::net::closeSocket(sock);
            ahs::net::cleanup();
            return result;
        }
        result.connected = true;

        int timeoutMs = 60000;
        ahs::net::setTimeout(sock, SO_RCVTIMEO, timeoutMs);
        ahs::net::setTimeout(sock, SO_SNDTIMEO, timeoutMs);

        std::ostringstream request;
        request << method << " " << path << " HTTP/1.1\r\n";
        request << "Host: " << config_.host << ":" << config_.port << "\r\n";
        request << "User-Agent: AHS-RTOS-ctl/22\r\n";
        request << "Connection: close\r\n";
        if (!body.empty()) {
            request << "Content-Type: application/json\r\n";
            request << "Content-Length: " << body.size() << "\r\n";
        }
        request << "\r\n";
        request << body;

        const std::string wire = request.str();
        std::size_t sent = 0;
        while (sent < wire.size()) {
            const int rc = ahs::net::sendBytes(sock, wire.data() + sent,
                                static_cast<int>(wire.size() - sent), 0);
            if (rc == ahs::net::socketError || rc == 0) {
                result.error = "request send failed";
                ahs::net::closeSocket(sock);
                ahs::net::cleanup();
                return result;
            }
            sent += static_cast<std::size_t>(rc);
        }

        std::string response;
        char buffer[16384];
        for (;;) {
            const int rc = ahs::net::receiveBytes(sock, buffer, sizeof(buffer), 0);
            if (rc == ahs::net::socketError || rc == 0) {
                break;
            }
            response.append(buffer, static_cast<std::size_t>(rc));
        }
        ahs::net::closeSocket(sock);
        ahs::net::cleanup();

        const std::size_t split = response.find("\r\n\r\n");
        if (split == std::string::npos) {
            result.error = "malformed HTTP response";
            return result;
        }
        const std::string head = response.substr(0, split);
        result.body = response.substr(split + 4);
        const std::size_t lineEnd = head.find("\r\n");
        if (lineEnd == std::string::npos || head.substr(0, 7) != "HTTP/1.") {
            result.error = "malformed HTTP status line";
            return result;
        }
        const std::string statusLine = head.substr(0, lineEnd);
        const std::size_t first = statusLine.find(' ');
        if (first == std::string::npos) {
            result.error = "malformed HTTP status line";
            return result;
        }
        try {
            result.status = std::stoi(statusLine.substr(first + 1));
        } catch (...) {
            result.error = "malformed HTTP status code";
        }
        return result;
    }

    const Config& config_;
};

// ---------------------------------------------------------------------------
// Staged request model (the operator's session request)
// ---------------------------------------------------------------------------

struct Phase {
    std::string type;  // "cpu" | "io"
    long long duration = 0;
};

struct TaskSpec {
    long long id = 0;
    long long arrival = 0;
    long long priority = 0;
    long long deadline = 0;
    long long period = 0;
    long long wcet = 0;
    std::vector<Phase> phases;
    std::string criticality = "unspecified";
};

struct StagedRequest {
    std::string scheduler = "edf";
    long long cores = 2;
    long long quantum = 0;  // only meaningful for "rr"
    std::string experimentName;
    std::vector<TaskSpec> tasks;
    ahs::api::JsonValue captureMetadata = ahs::api::JsonValue::makeObject();
};

bool taskExists(const StagedRequest& request, long long id) {
    for (const TaskSpec& task : request.tasks) {
        if (task.id == id) {
            return true;
        }
    }
    return false;
}

ahs::api::JsonValue taskToJson(const TaskSpec& task) {
    ahs::api::JsonValue json = ahs::api::JsonValue::makeObject();
    json.put("id", ahs::api::JsonValue::makeInteger(task.id));
    json.put("arrival", ahs::api::JsonValue::makeInteger(task.arrival));
    json.put("priority", ahs::api::JsonValue::makeInteger(task.priority));
    json.put("deadline", ahs::api::JsonValue::makeInteger(task.deadline));
    json.put("period", ahs::api::JsonValue::makeInteger(task.period));
    json.put("wcet", ahs::api::JsonValue::makeInteger(task.wcet));
    if (task.criticality != "unspecified") {
        json.put("criticality", ahs::api::JsonValue::makeString(task.criticality));
    }
    ahs::api::JsonValue phases = ahs::api::JsonValue::makeArray();
    for (const Phase& phase : task.phases) {
        ahs::api::JsonValue phaseJson = ahs::api::JsonValue::makeObject();
        phaseJson.put("type",
                      ahs::api::JsonValue::makeString(phase.type));
        phaseJson.put("duration",
                      ahs::api::JsonValue::makeInteger(phase.duration));
        phases.push(phaseJson);
    }
    json.put("phases", phases);
    return json;
}

bool jsonToTask(const ahs::api::JsonValue& json, TaskSpec& task) {
    task = TaskSpec{};
    const ahs::api::JsonValue* idJson = json.find("id");
    const ahs::api::JsonValue* arrivalJson = json.find("arrival");
    const ahs::api::JsonValue* priorityJson = json.find("priority");
    const ahs::api::JsonValue* deadlineJson = json.find("deadline");
    const ahs::api::JsonValue* periodJson = json.find("period");
    const ahs::api::JsonValue* wcetJson = json.find("wcet");
    const ahs::api::JsonValue* phasesJson = json.find("phases");
    if (idJson == nullptr || arrivalJson == nullptr ||
        priorityJson == nullptr || deadlineJson == nullptr ||
        periodJson == nullptr || wcetJson == nullptr || phasesJson == nullptr) {
        return false;
    }
    const auto id = idJson->asInteger();
    const auto arrival = arrivalJson->asInteger();
    const auto priority = priorityJson->asInteger();
    const auto deadline = deadlineJson->asInteger();
    const auto period = periodJson->asInteger();
    const auto wcet = wcetJson->asInteger();
    const std::vector<ahs::api::JsonValue>* phases = phasesJson->asArray();
    if (!id.has_value() || !arrival.has_value() || !priority.has_value() ||
        !deadline.has_value() || !period.has_value() || !wcet.has_value() ||
        phases == nullptr) {
        return false;
    }
    task.id = *id;
    task.arrival = *arrival;
    task.priority = *priority;
    task.deadline = *deadline;
    task.period = *period;
    task.wcet = *wcet;
    if (const auto* field = json.find("criticality")) {
        if (!field->asString() || !ahs::parseTaskCriticality(*field->asString())) return false;
        task.criticality = *field->asString();
    }
    for (const ahs::api::JsonValue& phaseJson : *phases) {
        const ahs::api::JsonValue* typeJson = phaseJson.find("type");
        const ahs::api::JsonValue* durationJson = phaseJson.find("duration");
        const std::string* type = typeJson != nullptr ? typeJson->asString()
                                                      : nullptr;
        const auto duration =
            durationJson != nullptr ? durationJson->asInteger()
                                    : std::nullopt;
        if (type == nullptr || !duration.has_value() ||
            (*type != "cpu" && *type != "io" && *type != "CPU" && *type != "IO")) {
            return false;
        }
        Phase phase;
        phase.type = (*type == "cpu" || *type == "CPU") ? "cpu" : "io";
        phase.duration = *duration;
        task.phases.push_back(phase);
    }
    return !task.phases.empty();
}

ahs::api::JsonValue requestToJson(const StagedRequest& request) {
    ahs::api::JsonValue json = ahs::api::JsonValue::makeObject();
    if (!request.experimentName.empty()) {
        json.put("experimentName",
                 ahs::api::JsonValue::makeString(request.experimentName));
    }
    json.put("scheduler",
             ahs::api::JsonValue::makeString(request.scheduler));
    json.put("cores", ahs::api::JsonValue::makeInteger(request.cores));
    if (request.scheduler == "rr" && request.quantum > 0) {
        json.put("quantum", ahs::api::JsonValue::makeInteger(request.quantum));
    }
    ahs::api::JsonValue tasks = ahs::api::JsonValue::makeArray();
    for (const TaskSpec& task : request.tasks) {
        tasks.push(taskToJson(task));
    }
    ahs::api::JsonValue workload = ahs::api::JsonValue::makeObject();
    workload.put("tasks", tasks);
    json.put("workload", workload);
    if (request.captureMetadata.size() > 0) json.put("metadata", request.captureMetadata);
    return json;
}

bool loadRequest(const Config& config, StagedRequest& request) {
    const std::string text = readFile(pathOf(config, "request.json"));
    if (text.empty()) {
        request = StagedRequest{};
        return false;
    }
    ahs::api::JsonValue json;
    ahs::api::JsonParseError error;
    if (!ahs::api::parseJson(text, json, error)) {
        request = StagedRequest{};
        return false;
    }
    const ahs::api::JsonValue* schedulerJson = json.find("scheduler");
    const ahs::api::JsonValue* coresJson = json.find("cores");
    const ahs::api::JsonValue* quantumJson = json.find("quantum");
    const ahs::api::JsonValue* nameJson = json.find("experimentName");
    const ahs::api::JsonValue* tasksJson = json.find("tasks");
    const std::string* scheduler =
        schedulerJson != nullptr ? schedulerJson->asString() : nullptr;
    const auto cores = coresJson != nullptr ? coresJson->asInteger()
                                            : std::nullopt;
    const auto quantum = quantumJson != nullptr ? quantumJson->asInteger()
                                                : std::nullopt;
    const std::string* name =
        nameJson != nullptr ? nameJson->asString() : nullptr;
    const std::vector<ahs::api::JsonValue>* tasks =
        tasksJson != nullptr ? tasksJson->asArray() : nullptr;
    if (scheduler == nullptr || !cores.has_value() || !quantum.has_value() ||
        tasks == nullptr) {
        request = StagedRequest{};
        return false;
    }
    request.scheduler = *scheduler;
    request.cores = *cores;
    request.quantum = *quantum;
    request.experimentName = name != nullptr ? *name : std::string();
    const auto* captureMetadata = json.find("captureMetadata");
    request.captureMetadata = captureMetadata && captureMetadata->isObject()
        ? *captureMetadata : ahs::api::JsonValue::makeObject();
    request.tasks.clear();
    for (const ahs::api::JsonValue& taskJson : *tasks) {
        TaskSpec task;
        if (jsonToTask(taskJson, task)) {
            request.tasks.push_back(task);
        }
    }
    return !request.tasks.empty();
}

// The staged request body itself is a JSON object identical in shape to the
// API payload: {scheduler, cores, quantum?, experimentName?, tasks:[...]}.
bool saveRequest(const Config& config, const StagedRequest& request) {
    ahs::api::JsonValue json = ahs::api::JsonValue::makeObject();
    json.put("scheduler", ahs::api::JsonValue::makeString(request.scheduler));
    json.put("cores", ahs::api::JsonValue::makeInteger(request.cores));
    json.put("quantum", ahs::api::JsonValue::makeInteger(request.quantum));
    if (!request.experimentName.empty()) {
        json.put("experimentName",
                 ahs::api::JsonValue::makeString(request.experimentName));
    }
    ahs::api::JsonValue tasks = ahs::api::JsonValue::makeArray();
    for (const TaskSpec& task : request.tasks) {
        tasks.push(taskToJson(task));
    }
    json.put("tasks", tasks);
    if (request.captureMetadata.size() > 0) json.put("captureMetadata", request.captureMetadata);
    json.put("_comment",
             ahs::api::JsonValue::makeString(
                 "AHS-RTOS ahsctl session request. The REST API is the "
                 "authority: it re-validates this payload on every run."));
    return writeFile(pathOf(config, "request.json"), json.serialize() + "\n");
}

bool loadResult(const Config& config, std::string& document) {
    document = readFile(pathOf(config, "result.json"));
    return !document.empty();
}

bool saveResult(const Config& config, const std::string& document) {
    return writeFile(pathOf(config, "result.json"), document);
}

// A staged request is the identity of the operator's current workload.  A
// result from an earlier request must never be presented as the result of the
// current request.  Invalidate the stored result whenever the staged request
// changes or a new execution is attempted.
bool invalidateResult(const Config& config) {
    const std::string resultPath = pathOf(config, "result.json");
    if (std::remove(resultPath.c_str()) == 0) {
        return true;
    }
    // std::remove also reports failure when the file does not exist.  That is
    // already the desired state.
    return readFile(resultPath).empty();
}

std::string canonicalSchedulerId(const std::string& scheduler) {
    // Normalizes every accepted spelling (phase16, phase17, gedf, g-edf,
    // global-edf) to the single engine identifier for stored-result
    // equivalence checks. Single source of truth: SchedulerNames.h.
    return ctl::apiSchedulerId(scheduler);
}

bool resultMatchesRequest(const StagedRequest& request,
                          const ahs::api::JsonValue& result) {
    const std::string resultScheduler =
        canonicalSchedulerId(stringOf(at(result, {"mode"}), stringOf(at(result, {"scheduler"}))));
    const std::string requestedScheduler =
        canonicalSchedulerId(request.scheduler);
    const long long resultCores = intOf(at(result, {"core_count"}), -1);
    if (resultScheduler != requestedScheduler || resultCores != request.cores) {
        return false;
    }

    if (requestedScheduler == "rr" && intOf(at(result, {"quantum"})) !=
        (request.quantum > 0 ? request.quantum : 2)) return false;

    const ahs::api::JsonValue* workload = at(result, {"workload"});
    const ahs::api::JsonValue* resultTasks =
        workload != nullptr ? at(*workload, {"tasks"}) : nullptr;
    if (resultTasks == nullptr || !resultTasks->isArray() ||
        resultTasks->asArray()->size() != request.tasks.size()) {
        return false;
    }

    const auto& array = *resultTasks->asArray();
    for (const TaskSpec& expected : request.tasks) {
        const ahs::api::JsonValue* found = nullptr;
        for (const ahs::api::JsonValue& candidate : array) {
            if (intOf(candidate.find("id"), -1) == expected.id) {
                found = &candidate;
                break;
            }
        }
        if (found == nullptr ||
            intOf(found->find("arrival"), -1) != expected.arrival ||
            intOf(found->find("priority"), -1) != expected.priority ||
            intOf(found->find("deadline"), -1) != expected.deadline ||
            intOf(found->find("period"), -1) != expected.period ||
            intOf(found->find("wcet"), -1) != expected.wcet ||
            stringOf(found->find("criticality"), "unspecified") != expected.criticality) {
            return false;
        }

        const ahs::api::JsonValue* phases = found->find("phases");
        if (phases == nullptr || !phases->isArray() ||
            phases->asArray()->size() != expected.phases.size()) {
            return false;
        }
        const auto& phaseArray = *phases->asArray();
        for (std::size_t i = 0; i < expected.phases.size(); ++i) {
            const Phase& phase = expected.phases[i];

            // The CLI stores phase types using the operator-facing spelling
            // ("cpu"/"io"), while the authoritative engine normalizes them to
            // ("CPU"/"IO").  Phase identity is case-insensitive; duration and
            // ordering remain exact.  This prevents a valid engine result from
            // being incorrectly classified as stale.
            std::string resultPhaseType =
                stringOf(phaseArray[i].find("type"));
            std::string expectedPhaseType = phase.type;

            std::transform(
                resultPhaseType.begin(),
                resultPhaseType.end(),
                resultPhaseType.begin(),
                [](unsigned char ch) {
                    return static_cast<char>(std::tolower(ch));
                });

            std::transform(
                expectedPhaseType.begin(),
                expectedPhaseType.end(),
                expectedPhaseType.begin(),
                [](unsigned char ch) {
                    return static_cast<char>(std::tolower(ch));
                });

            if (resultPhaseType != expectedPhaseType ||
                intOf(phaseArray[i].find("duration"), -1) != phase.duration) {
                return false;
            }
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Console helpers
// ---------------------------------------------------------------------------

void line() {
    std::cout << "--------------------------------" << std::endl;
}

// ---------------------------------------------------------------------------
// Argument parser
// ---------------------------------------------------------------------------

struct Args {
    std::vector<std::string> values;
    std::map<std::string, std::string> flags;

    std::optional<std::string> flag(const std::string& name) const {
        const auto found = flags.find(name);
        if (found == flags.end()) {
            return std::nullopt;
        }
        return found->second;
    }

    std::optional<long long> flagInt(const std::string& name) const {
        const auto value = flag(name);
        if (!value.has_value()) {
            return std::nullopt;
        }
        try {
            std::size_t parsed = 0;
            const long long number = std::stoll(*value, &parsed);
            if (parsed != value->size()) return std::nullopt;
            return number;
        } catch (...) {
            return std::nullopt;
        }
    }
};

bool hasHelpRequest(const Args& args) {
    if (args.flag("help").has_value()) {
        return true;
    }
    for (const auto& value : args.values) {
        if (value == "help" || value == "-h" || value == "--help") {
            return true;
        }
    }
    return false;
}

bool parseArgs(const std::vector<std::string>& tokens, Args& args) {
    args = Args{};
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const std::string& token = tokens[i];
        if (token.size() >= 2 && token.compare(0, 2, "--") == 0) {
            const std::string body = token.substr(2);
            const std::size_t equals = body.find('=');
            const std::string name = body.substr(0, equals);
            std::string value;
            if (equals != std::string::npos) {
                value = body.substr(equals + 1);
            } else if (body == "json" || body == "help" || body == "remote") {
                value = "true";
            } else {
                if (i + 1 >= tokens.size() || tokens[i + 1].starts_with("--")) {
                    return false;
                }
                value = tokens[++i];
            }
            if (name.empty() || !args.flags.emplace(name, std::move(value)).second) return false;
        } else if (token == "-h") {
            args.flags["help"] = "true";
        } else {
            args.values.push_back(token);
        }
    }
    return true;
}

bool flagBool(const Args& args, const std::string& name) {
    const auto value = args.flag(name);
    return value.has_value() && *value == "true";
}

// ---------------------------------------------------------------------------
// Client-side task validation (mirrors the API rules; the API is the
// authority and re-validates every submitted payload)
// ---------------------------------------------------------------------------

std::string validateTaskSpec(const TaskSpec& task,
                             const StagedRequest& request,
                             bool allowDuplicate) {
    if (task.id <= 0) {
        return "invalid task id: must be a positive integer";
    }
    if (!allowDuplicate && taskExists(request, task.id)) {
        return "duplicate task id: " + std::to_string(task.id);
    }
    if (task.arrival < 0 || task.priority < 0 || task.deadline < 0 ||
        task.period < 0 || task.wcet < 0) {
        return "invalid task fields: arrival/priority/deadline/period/wcet "
               "must be >= 0";
    }
    if (task.phases.empty()) {
        return "invalid phase list: at least one phase is required";
    }
    for (const Phase& phase : task.phases) {
        if (phase.type != "cpu" && phase.type != "io") {
            return "invalid phase type: '" + phase.type + "' (cpu|io)";
        }
        if (phase.duration < 1) {
            return "invalid phase duration: must be >= 1";
        }
    }
    return "";
}

long long cpuDemand(const TaskSpec& task) {
    long long total = 0;
    for (const Phase& phase : task.phases) {
        if (phase.type == "cpu") {
            total += phase.duration;
        }
    }
    return total;
}

long long ioDemand(const TaskSpec& task) {
    long long total = 0;
    for (const Phase& phase : task.phases) {
        if (phase.type == "io") {
            total += phase.duration;
        }
    }
    return total;
}

bool parsePhases(const std::string& spec, std::vector<Phase>& phases) {
    // --phases cpu:8,io:4,cpu:3  (single comma-separated argument)
    phases.clear();
    std::size_t begin = 0;
    while (begin <= spec.size()) {
        const std::size_t comma = spec.find(',', begin);
        const std::string part =
            spec.substr(begin, comma == std::string::npos
                                    ? std::string::npos
                                    : comma - begin);
        const std::size_t colon = part.find(':');
        if (colon == std::string::npos) {
            return false;
        }
        Phase phase;
        phase.type = part.substr(0, colon);
        std::transform(phase.type.begin(), phase.type.end(), phase.type.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        const auto duration = part.substr(colon + 1);
        try {
            std::size_t consumed = 0;
            phase.duration = std::stoll(duration, &consumed);
            if (consumed != duration.size()) return false;
        } catch (...) {
            return false;
        }
        phases.push_back(phase);
        if (comma == std::string::npos) {
            break;
        }
        begin = comma + 1;
    }
    return !phases.empty();
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

int printUsage() {
    std::cout
        << "AHS-RTOS control terminal (ahsctl)\n"
        << "\n"
        << "Usage:\n"
        << "  ahsctl [--api-url http://127.0.0.1:PORT] [--state-dir DIR]\n"
        << "         <command> [options]\n"
        << "\n"
        << "Global options:\n"
        << "  --api-url URL   REST API endpoint (default "
        << kDefaultApiUrl << ")\n"
        << "  --state-dir DIR operator session state (default "
        << "%USERPROFILE%\\.ahsrtos)\n"
        << "\n"
        << "Commands:\n"
        << "  status                       API health + last recorded experiment\n"
        << "  task create <options>        stage a task for the next experiment\n"
        << "      --id N --arrival N --deadline N --priority N\n"
        << "      [--period N] [--wcet N] [--criticality unspecified|soft|hard]\n"
        << "      --phases cpu:X,io:Y,...  or  --cpu X --io Y\n"
        << "  task list                    list staged tasks\n"
        << "  task clear                   remove all staged tasks\n"
        << "  task import <capture.json>    replace staged tasks with a converted Linux capture\n"
        << "  workload classify [--cores N] engine workload profile\n"
        << "  scheduler analyze [--cores N] [--quantum Q]  engine runs + measured ranking\n"
        << "  scheduler list               print the supported scheduler names\n"
        << "  experiment run <options>     run the staged request (POST)\n"
        << "      [--scheduler S] [--cores N] [--name N] [--quantum Q]\n"
        << "      [--json]                 print the raw JSON document\n"
        << "  experiment status            summary of the last recorded run\n"
        << "  queue status                 queue statistics of the last run\n"
        << "  cores status                 per-core diagnostics (last run)\n"
        << "  trace [--tail N]             recorded engine events (operator form)\n"
        << "  trace task <task-id>         events of one task\n"
        << "  replay [--step T]            deterministic replay of the recorded trace\n"
        << "  compare [--schedulers a,b,c] same workload; defaults to all public schedulers\n"
        << "      [--cores N] [--quantum Q]\n"
        << "  report [--compare a,b,c]     master terminal demonstration (defaults to all)\n"
        << "      [--cores N] [--quantum Q]\n"
        << "      [--cores N]              the recorded experiment\n"
        << "  version                      show software/build identity (Phase 24)\n"
        << "  experiment list              list stored experiments (Phase 24)\n"
        << "  experiment show <id>         show manifest for stored experiment\n"
        << "  experiment validate <id>     validate stored experiment result\n"
        << "  experiment replay <id>       replay stored experiment and compare\n"
        << "  benchmark profiles [--remote] list reproducible workload profiles (add --remote for API)\n"
        << "  benchmark generate --profile P --tasks N --seed S --output FILE\n"
        << "                              deterministic workload generation\n"
        << "  benchmark run [options] [--remote]\n"
        << "      [--profile P] [--schedulers LIST] [--cores LIST] [--seeds LIST]\n"
        << "      [--reps N] [--tasks N] [--util U] [--output DIR] [--id ID]\n"
        << "                              reproducible matrix via REAL engine (local) or POST /benchmarks (--remote)\n"
        << "  benchmark list [--remote] [--input DIR]\n"
        << "                              list stored benchmarks (local FS or API)\n"
        << "  benchmark compare --input DIR  deterministic scheduler comparison\n"
        << "  benchmark validate --input DIR validate results + stale protection\n"
        << "  benchmark report --input DIR   research-quality benchmark report\n"
        << "  benchmark export --input DIR   export manifest/CSV/JSON\n"
        << "  benchmark replay [--remote] [--profile P --scheduler S --cores N --seed N] [--id ID]\n"
        << "                              reproducibility verification (local or API)\n"
        << "\n"
        << "The terminal is an OPERATOR view of the same authoritative\n"
        << "execution the dashboard visualizes: experiment and task ids\n"
        << "come from the REST API response and match the dashboard.\n";
    return 0;
}

int printCommandHelp(const std::string& command, const std::string& sub) {
    if (command == "experiment" && sub == "run") {
        std::cout << "Usage: ahsctl experiment run [--scheduler auto|S] [--cores N] [--name NAME] [--quantum Q] [--json]\n"
                 << "Run the staged task set against the configured AHS-RTOS API.\n"
                 << "The command rejects empty staged workloads unless a task has been created with 'ahsctl task create'.\n";
        return 0;
    }
    if (command == "experiment" && sub == "show") {
        std::cout << "Usage: ahsctl experiment show <id>\n"
                 << "Display the manifest for a stored experiment and fail if it is stale or malformed.\n";
        return 0;
    }
    if (command == "experiment" && sub == "validate") {
        std::cout << "Usage: ahsctl experiment validate <id>\n"
                 << "Recompute the canonical request and hashes and report whether the manifest is truthful.\n";
        return 0;
    }
    if (command == "experiment" && sub == "replay") {
        std::cout << "Usage: ahsctl experiment replay <id>\n"
                 << "Replay a stored experiment to verify its determinism and compare the canonical result against the original manifest.\n";
        return 0;
    }
    if (command == "task" && sub == "create") {
        std::cout << "Usage: ahsctl task create --id N --arrival N --deadline N --priority N [--period N] [--wcet N] [--phases cpu:X,io:Y,...]\n";
        return 0;
    }
    return printUsage();
}


struct ApiFailure {
    explicit operator bool() const {
        return status < 200 || status >= 300 || !error.empty() || !code.empty();
    }
    int status = 0;
    std::string error;
    std::string code;
    std::string field;
    std::string message;
};

ApiFailure extractApiError(const HttpResult& http,
                           ahs::api::JsonValue& parsed) {
    ApiFailure failure;
    failure.status = http.status;
    failure.error = http.error;
    ahs::api::JsonParseError parseError;
    if (!http.error.empty()) return failure;
    if (!ahs::api::parseJson(http.body, parsed, parseError)) {
        failure.error = "Invalid JSON in the API response: " + parseError.message;
        return failure;
    }
    const ahs::api::JsonValue* error = at(parsed, {"error"});
    if (error == nullptr) {
        return failure;
    }
    failure.code = stringOf(at(*error, {"code"}));
    failure.field = stringOf(at(*error, {"field"}));
    failure.message = stringOf(at(*error, {"message"}));
    if (failure.code.empty()) failure.code = "http_error";
    return failure;
}

int printApiError(const ApiFailure& failure) {
    std::cout << "AHS-RTOS API ERROR" << std::endl;
    if (!failure.error.empty()) {
        std::cout << "Transport : " << failure.error << std::endl;
    } else {
        std::cout << "HTTP      : " << failure.status << std::endl;
        std::cout << "Code      : "
                  << (failure.code.empty() ? "http_error" : failure.code)
                  << std::endl;
        std::cout << "Field     : "
                  << (failure.field.empty() ? "-" : failure.field)
                  << std::endl;
        std::cout << "Message   : "
                  << (failure.message.empty() ? "(no detail)"
                                              : failure.message)
                  << std::endl;
    }
    return 2;
}

// Prints the concise experiment summary shared by run/status paths.
void printExperimentSummary(const ahs::api::JsonValue& doc) {
    const std::string experimentId = stringOf(at(doc, {"experiment_id"}));
    const long long cores = intOf(at(doc, {"core_count"}));
    const ahs::api::JsonValue* execution = at(doc, {"execution"});
    const bool skipped = execution != nullptr &&
                         at(*execution, {"skipped"}) != nullptr &&
                         boolOf(at(*execution, {"skipped"}));

    std::cout << "AHS-RTOS ENGINE" << std::endl;
    line();
    std::cout << "Experiment : " << (experimentId.empty() ? "-" : experimentId)
              << std::endl;
    report::printRecordedScheduler(doc, std::cout);
    std::cout << "Cores      : " << cores << std::endl;
    std::cout << "State      : "
              << (skipped ? "SKIPPED - " + stringOf(at(*execution, {"reason"}))
                          : "COMPLETE (batch engine; no live RUNNING window)")
              << std::endl;

    if (execution == nullptr || skipped) {
        return;
    }

    const long long totalTime = intOf(at(*execution, {"total_time"}));
    const long long busy = intOf(at(*execution, {"cpu_busy_time"}));
    const long long idle = intOf(at(*execution, {"cpu_idle_time"}));
    const long long completed =
        static_cast<long long>(
            at(*execution, {"completions"}) != nullptr
                ? at(*execution, {"completions"})->size()
                : 0);

    std::cout << "Engine Time: " << totalTime << std::endl;
    std::cout << "Busy       : " << busy << "  Idle: " << idle << std::endl;
    std::cout << "Completed  : " << completed << std::endl;

    const ahs::api::JsonValue* queue = at(*execution, {"queue"});
    if (queue != nullptr) {
        const long long maxReady = intOf(at(*queue, {"max_ready"}));
        const long long enqueues = intOf(at(*queue, {"successful_enqueues"}));
        std::cout << "Queue     : " << stringOf(at(*queue, {"mode"}))
                  << " queue | max_ready=" << maxReady
                  << " | enqueues=" << enqueues << std::endl;
    }

    const ahs::api::JsonValue* events = at(*execution, {"events"});
    if (events != nullptr && events->isArray() && !events->asArray()->empty()) {
        const ahs::api::JsonValue& last = events->asArray()->back();
        std::cout << "Last Event : ";
        std::cout << "T=" << intOf(at(last, {"time"})) << " "
                  << eventTypeName(stringOf(at(last, {"type"})));
        const std::string taskId = stringOf(at(last, {"task"}));
        if (!taskId.empty()) {
            std::cout << " " << taskLabel(std::stoll(taskId));
        }
        const std::string core = stringOf(at(last, {"core"}));
        const std::string target = stringOf(at(last, {"target_core"}));
        if (!core.empty()) {
            std::cout << " core " << core;
        }
        if (!target.empty()) {
            std::cout << " -> " << target;
        }
        std::cout << std::endl;
    }
}

int commandStatus(const Config& config, HttpClient& client) {
    const HttpResult health = client.getHealth();
    if (!health.error.empty() || health.status != 200) {
        std::cout << "API STATUS" << std::endl;
        std::cout << "State     : UNREACHABLE (" << health.error << ")"
                  << std::endl;
        return 0;
    }
    ahs::api::JsonValue parsed;
    ahs::api::JsonParseError parseError;
    std::cout << "API STATUS" << std::endl;
    std::cout << "State     : ONLINE" << std::endl;
    if (ahs::api::parseJson(health.body, parsed, parseError)) {
        std::cout << "Health    : " << stringOf(at(parsed, {"status"}))
                  << std::endl;
    }
    std::string document;
    if (loadResult(config, document)) {
        ahs::api::JsonValue result;
        if (ahs::api::parseJson(document, result, parseError)) {
            std::cout << std::endl;
            printExperimentSummary(result);
            std::cout << std::endl;
            std::cout << "RECORDED RESULT" << std::endl;
            std::cout << "(the CLI stores the authoritative response "
                         "document; the dashboard\n"
                      << " uses the same experiment_id for correlation)"
                      << std::endl;
        }
    } else {
        std::cout << std::endl;
        std::cout << "NO RECORDED EXPERIMENT" << std::endl;
        std::cout << "Run 'ahsctl experiment run' to produce the first "
                     "authoritative result."
                  << std::endl;
    }
    return 0;
}

int commandSchedulerList() {
    std::cout << "SUPPORTED SCHEDULERS" << std::endl;
    line();
    // One source of truth: the engine's public scheduler catalog
    // (src/application/SchedulerNames.h). phaseNN aliases are accepted by
    // the API for compatibility but never advertised to operators.
    const std::vector<ahs::app::SchedulerDescriptor> catalog =
        ahs::app::comparisonSchedulers();
    for (std::size_t row = 0;; row += 3) {
        bool any = false;
        std::ostringstream cells;
        for (std::size_t col = 0; col < 3; ++col) {
            const std::size_t index = row + col;
            if (index < catalog.size()) {
                cells << std::setw(19) << std::left
                      << catalog[index].name;
                any = true;
            }
        }
        if (!any) {
            break;
        }
        std::cout << cells.str() << std::endl;
    }
    std::cout << std::endl;
    return 0;
}

// ---------------------------------------------------------------------------
// task create / list / clear
// ---------------------------------------------------------------------------

int commandTaskCreate(const Config& config, const Args& args) {
    const auto id = args.flagInt("id");
    const auto arrival = args.flagInt("arrival");
    const auto deadline = args.flagInt("deadline");
    const auto priority = args.flagInt("priority");
    if (!id.has_value() || !arrival.has_value() || !deadline.has_value() ||
        !priority.has_value()) {
        std::cout << "task create requires --id --arrival --deadline "
                     "--priority"
                  << std::endl;
        return 1;
    }

    TaskSpec task;
    task.id = *id;
    task.arrival = *arrival;
    task.deadline = *deadline;
    task.priority = *priority;
    const auto period = args.flagInt("period");
    const auto wcet = args.flagInt("wcet");
    if ((args.flag("period") && !period) || (args.flag("wcet") && !wcet)) {
        std::cerr << "--period and --wcet require integer values.\n";
        return 1;
    }
    task.period = period.value_or(0);
    task.wcet = wcet.value_or(0);
    task.criticality = args.flag("criticality").value_or("unspecified");
    if (!ahs::parseTaskCriticality(task.criticality) ||
        (task.criticality != "unspecified" && task.deadline <= 0)) {
        std::cerr << "Use --criticality unspecified, soft, or hard. Soft and hard require a positive deadline.\n";
        return 1;
    }

    const auto phasesSpec = args.flag("phases");
    const auto cpu = args.flagInt("cpu");
    const auto io = args.flagInt("io");
    if ((args.flag("cpu") && !cpu) || (args.flag("io") && !io)) {
        std::cerr << "--cpu and --io require integer values.\n";
        return 1;
    }
    if (phasesSpec.has_value() && (cpu.has_value() || io.has_value())) {
        std::cout << "use either --phases or --cpu/--io, not both"
                  << std::endl;
        return 1;
    }
    if (phasesSpec.has_value()) {
        if (!parsePhases(*phasesSpec, task.phases)) {
            std::cout << "invalid --phases value; expected cpu:X,io:Y[,cpu:Z]"
                      << std::endl;
            return 1;
        }
    } else if (cpu.has_value() || io.has_value()) {
        // Convenience shorthand for the engine phase model CPU:N,IO:M.
        const long long cpuDuration = cpu.value_or(0);
        const long long ioDuration = io.value_or(0);
        if (cpuDuration < 1 && ioDuration < 1) {
            std::cout << "--cpu/--io demand must be >= 1" << std::endl;
            return 1;
        }
        if (cpuDuration >= 1) {
            Phase phase;
            phase.type = "cpu";
            phase.duration = cpuDuration;
            task.phases.push_back(phase);
        }
        if (ioDuration >= 1) {
            Phase phase;
            phase.type = "io";
            phase.duration = ioDuration;
            task.phases.push_back(phase);
        }
    } else {
        std::cout << "task create requires --phases cpu:X,io:Y[,cpu:Z] or "
                     "--cpu X --io Y"
                  << std::endl;
        return 1;
    }

    StagedRequest request;
    loadRequest(config, request);

    const std::string validationError =
        validateTaskSpec(task, request, false);
    if (!validationError.empty()) {
        std::cout << "TASK REJECTED" << std::endl;
        std::cout << "Reason : " << validationError << std::endl;
        return 3;
    }

    request.tasks.push_back(task);
    request.captureMetadata = ahs::api::JsonValue::makeObject();
    if (!saveRequest(config, request)) {
        std::cout << "STATE ERROR: could not write the session request."
                  << std::endl;
        return 1;
    }
    invalidateResult(config);

    std::cout << "AHS-RTOS" << std::endl;
    std::cout << "TASK CREATED (staged in the operator session)" << std::endl;
    line();
    std::cout << "Experiment : assigned at 'experiment run' by the REST API"
              << std::endl;
    std::cout << "Task       : " << taskLabel(task.id) << std::endl;
    std::cout << "State      : CREATED (submitted with the experiment request)"
              << std::endl;
    std::cout << "Arrival    : " << task.arrival << std::endl;
    std::cout << "Deadline   : " << task.deadline << std::endl;
    std::cout << "Priority   : " << task.priority << std::endl;
    std::cout << "Period     : " << task.period << std::endl;
    std::cout << "WCET       : "
              << (task.wcet > 0 ? std::to_string(task.wcet)
                                 : "NOT SPECIFIED")
              << std::endl;
    std::cout << "CPU Demand : " << cpuDemand(task) << std::endl;
    std::cout << "I/O Demand : " << ioDemand(task) << std::endl;

    std::vector<std::string> parts;
    for (const Phase& phase : task.phases) {
        parts.push_back(phase.type + ":" + std::to_string(phase.duration));
    }
    std::cout << "Phases     : " << joined(parts, " ") << std::endl;
    return 0;
}

int commandTaskImport(const Config& config, const std::string& file) {
    std::error_code error;
    const auto size = std::filesystem::file_size(file, error);
    if (error || size == 0 || size > 8 * 1024 * 1024) {
        std::cerr << "Capture file must exist and be at most 8 MiB.\n";
        return 1;
    }
    ahs::api::JsonValue record;
    ahs::api::JsonParseError parseError;
    if (!ahs::api::parseJson(readFile(file), record, parseError)) {
        std::cerr << "Could not parse the converted capture file.\n";
        return 1;
    }
    const auto* tasks = record.find("tasks");
    const auto id = stringOf(record.find("capture_id"));
    const auto tick = record.find("tick_ns") ? record.find("tick_ns")->asInteger() : std::nullopt;
    const auto* version = record.find("version");
    if (!version || version->asInteger() != 1 ||
        !tasks || !tasks->isArray() || tasks->size() == 0 || tasks->size() > 128 ||
        id.size() != 24 || id.find_first_not_of("0123456789abcdef") != std::string::npos ||
        !tick || *tick < 1000 || *tick > 100000000 || *tick % 1000 != 0) {
        std::cerr << "Use a conversion record exported by Linux Workload Capture.\n";
        return 1;
    }
    StagedRequest request;
    loadRequest(config, request);
    request.tasks.clear();
    for (const auto& item : *tasks->asArray()) {
        TaskSpec task;
        if (!jsonToTask(item, task)) {
            std::cerr << "Invalid task definition in capture.\n";
            return 3;
        }
        const auto invalid = validateTaskSpec(task, request, false);
        if (!invalid.empty() || (task.criticality != "unspecified" && task.deadline == 0)) {
            std::cerr << "Invalid captured task " << task.id << ": "
                      << (invalid.empty() ? "criticality requires a deadline" : invalid) << '\n';
            return 3;
        }
        request.tasks.push_back(std::move(task));
    }
    request.captureMetadata = ahs::api::JsonValue::makeObject();
    request.captureMetadata.put("linux_capture_id", ahs::api::JsonValue::makeString(id));
    request.captureMetadata.put("linux_capture_tick_ns", ahs::api::JsonValue::makeString(std::to_string(*tick)));
    request.captureMetadata.put("linux_capture_artifact",
        ahs::api::JsonValue::makeString(id + "-" + std::to_string(*tick) + "ns.json"));
    if (!saveRequest(config, request)) {
        std::cerr << "Could not save the captured task set.\n";
        return 1;
    }
    invalidateResult(config);
    std::cout << "Imported " << request.tasks.size() << " tasks from Linux capture " << id
              << " (" << *tick << " ns per tick).\n"
              << "Run AHS-CTL experiment run --scheduler auto to simulate the task set.\n";
    return 0;
}

int commandTaskList(const Config& config) {
    StagedRequest request;
    loadRequest(config, request);
    std::cout << "TASK POOL (staged)" << std::endl;
    line();
    if (request.tasks.empty()) {
        std::cout << "(no staged tasks)" << std::endl;
        std::cout << "Staged request: scheduler="
                  << ahs::app::schedulerDisplayName(request.scheduler)
                  << " cores=" << request.cores << std::endl;
        return 0;
    }
    for (const TaskSpec& task : request.tasks) {
        std::vector<std::string> parts;
        for (const Phase& phase : task.phases) {
            parts.push_back(phase.type + ":" + std::to_string(phase.duration));
        }
        std::cout << taskLabel(task.id) << " CREATED (staged)  arrival="
                  << task.arrival << " deadline=" << task.deadline
                  << " priority=" << task.priority << " cpu=" << cpuDemand(task)
                  << " io=" << ioDemand(task) << " phases=" + joined(parts, ",")
                  << std::endl;
    }
    std::cout << "Staged request: scheduler="
              << ahs::app::schedulerDisplayName(request.scheduler)
              << " cores=" << request.cores << " tasks="
              << request.tasks.size() << std::endl;
    return 0;
}

int commandTaskClear(const Config& config) {
    StagedRequest request;
    loadRequest(config, request);
    request.tasks.clear();
    request.captureMetadata = ahs::api::JsonValue::makeObject();
    if (!saveRequest(config, request)) {
        std::cout << "STATE ERROR: could not write the session request."
                  << std::endl;
        return 1;
    }
    invalidateResult(config);
    std::cout << "TASK POOL CLEARED" << std::endl;
    std::cout << "Scheduler : "
              << ahs::app::schedulerDisplayName(request.scheduler)
              << std::endl;
    std::cout << "Cores     : " << request.cores << std::endl;
    return 0;
}

// ---------------------------------------------------------------------------
// Workload classification and scheduler analysis (both engine-produced)
// ---------------------------------------------------------------------------

int commandWorkloadClassify(const Config& config, HttpClient& client,
                            const Args& args) {
    StagedRequest request;
    loadRequest(config, request);
    request.cores = args.flagInt("cores").value_or(request.cores);
    const auto http = client.classifyWorkload(requestToJson(request).serialize() + "\n");
    ahs::api::JsonValue doc;
    const ApiFailure failure = extractApiError(http, doc);
    if (failure) {
        printApiError(failure);
        return 2;
    }
    const auto* profile = at(doc, {"workload", "classification"});
    if (!profile || !boolOf(profile->find("valid"))) {
        std::cout << "Engine workload classification unavailable.\n";
        return 2;
    }
    std::cout << "WORKLOAD CLASSIFICATION\n";
    line();
    report::printWorkloadClassification(*profile, std::cout);
    std::cout << "To select and execute the measured winner: ahsctl experiment run --scheduler auto --cores "
              << request.cores << '\n';
    return 0;
}

bool applyCoreCount(const Args& args, StagedRequest& request) {
    if (!args.flag("cores")) return true;
    const auto cores = args.flagInt("cores");
    if (!cores || *cores < 1 || *cores > 64) {
        std::cerr << "Core count must be an integer from 1 to 64.\n";
        return false;
    }
    request.cores = *cores;
    return true;
}

bool applyComparisonSettings(const Args& args, StagedRequest& request) {
    if (!applyCoreCount(args, request)) return false;
    if (!args.flag("quantum")) return true;
    const auto quantum = args.flagInt("quantum");
    if (!quantum || *quantum <= 0 || *quantum > 2147483647) {
        std::cerr << "Round Robin trial quantum must be a positive 32-bit integer.\n";
        return false;
    }
    request.quantum = *quantum;
    return true;
}

int commandSchedulerAnalyze(const Config& config, HttpClient& client,
                            const Args& args) {
    StagedRequest request;
    loadRequest(config, request);
    if (!applyComparisonSettings(args, request)) return 1;
    const long long cores =
        request.cores > 0 ? request.cores : 2;

    std::cout << "SCHEDULER ANALYSIS\n"
              << "Cores: " << cores << " | Round Robin trial quantum: "
              << (request.quantum > 0 ? request.quantum : 2) << " ticks\n";
    std::vector<std::string> schedulers;
    for (const ahs::app::SchedulerDescriptor& entry :
         ahs::app::comparisonSchedulers()) {
        schedulers.push_back(entry.id);
    }

    auto runner = [&](const std::string& scheduler, long long runCores) {
        StagedRequest run = request;
        run.scheduler = ctl::apiSchedulerId(scheduler);
        run.cores = runCores;
        const ahs::api::JsonValue payload = requestToJson(run);
        const HttpResult http =
            client.compareRun(payload.serialize() + "\n");
        ahs::api::JsonValue parsed;
        const ApiFailure failure = extractApiError(http, parsed);
        report::ApiRunResult result;
        result.ok = !failure;
        result.status = failure.status;
        result.transportError = failure.error;
        result.code = failure.code;
        result.field = failure.field;
        if (result.ok) {
            result.document = parsed;
        }
        return result;
    };

    std::cout << std::endl;
    std::cout << "ENGINE-MEASURED COMPARISON" << std::endl;
    line();
    const std::vector<report::ComparisonRow> rows =
        report::buildComparison(runner, schedulers, cores, std::cout, false);
    report::printComparisonOutcome(rows, std::cout);
    return 0;
}

// ---------------------------------------------------------------------------
// experiment run / status
// ---------------------------------------------------------------------------

int commandExperimentRun(const Config& config, HttpClient& client,
                         const Args& args) {
    StagedRequest request;
    loadRequest(config, request);

    const auto scheduler = args.flag("scheduler");
    if (scheduler.has_value()) {
        // Normalize operator spellings (gedf, g-edf) onto the engine id.
        request.scheduler = ctl::apiSchedulerId(*scheduler);
    }
    if (!applyCoreCount(args, request)) return 1;
    const auto quantum = args.flagInt("quantum");
    if (args.flag("quantum") && (!quantum || (request.scheduler != "rr" && request.scheduler != "auto") ||
                                *quantum <= 0 || *quantum > 2147483647)) {
        std::cout << "A custom quantum requires rr or auto and a positive 32-bit integer." << std::endl;
        return 1;
    }
    if (request.scheduler != "rr") request.quantum = 0;
    if (quantum.has_value()) {
        request.quantum = *quantum;
    }
    const auto name = args.flag("name");
    if (name.has_value()) {
        request.experimentName = *name;
    }

    if (request.tasks.empty()) {
        std::cout << "EXPERIMENT REJECTED" << std::endl;
        std::cout << "Reason : no staged tasks; use 'ahsctl task create' "
                     "first"
                  << std::endl;
        return 3;
    }

    // A new execution attempt supersedes any previous result, even when the
    // API is unreachable or rejects the request.  This prevents report/status
    // from accidentally showing an older experiment as the current run.
    invalidateResult(config);

    std::optional<ahs::api::JsonValue> selectedTrial;
    if (request.scheduler == "auto") {
        StagedRequest probe = request;
        probe.scheduler = "fcfs";
        const auto classify = client.classifyWorkload(requestToJson(probe).serialize() + "\n");
        ahs::api::JsonValue classification;
        if (const auto problem = extractApiError(classify, classification); problem) {
            printApiError(problem);
            return 3;
        }
        const auto* profile = at(classification, {"workload", "classification"});
        if (!profile || !boolOf(profile->find("valid"))) {
            std::cerr << "The engine did not return a valid workload profile.\n";
            return 3;
        }
        const auto expectedProfile = profile->serialize();
        const bool jsonOnly = flagBool(args, "json");
        if (!jsonOnly) {
            std::cout << "WORKLOAD CLASSIFICATION AND SYSTEM LOAD\n";
            report::printWorkloadClassification(*profile, std::cout);
        }
        std::vector<std::string> policies;
        for (const auto& policy : ahs::app::comparisonSchedulers()) policies.push_back(policy.id);
        std::map<std::string, ahs::api::JsonValue> trials;
        auto runTrial = [&](const std::string& policy, long long) {
            probe.scheduler = ctl::apiSchedulerId(policy);
            const auto reply = client.compareRun(requestToJson(probe).serialize() + "\n");
            report::ApiRunResult trial;
            const auto failure = extractApiError(reply, trial.document);
            trial.ok = !failure;
            trial.status = failure.status;
            trial.code = failure.code;
            trial.field = failure.field;
            trial.transportError = failure.error;
            if (trial.ok) {
                const auto* trialProfile = at(trial.document, {"workload", "classification"});
                if (!trialProfile || trialProfile->serialize() != expectedProfile) {
                    trial.ok = false;
                    trial.code = "workload_profile_mismatch";
                    trial.field = "workload.classification";
                }
            }
            if (trial.ok) trials.emplace(policy, trial.document);
            return trial;
        };
        std::ostringstream quiet;
        std::ostream& comparisonOutput = jsonOnly ? static_cast<std::ostream&>(quiet) : std::cout;
        const auto rows = report::buildComparison(runTrial, policies, request.cores,
                                                   comparisonOutput, false);
        if (!jsonOnly) report::printComparisonOutcome(rows, comparisonOutput);
        const auto* winner = report::bestComparisonRow(rows);
        if (!winner) {
            std::cerr << "Automatic selection could not verify a winning trial.\n";
            return 2;
        }
        selectedTrial = trials.at(winner->scheduler);
        request.scheduler = ctl::apiSchedulerId(winner->scheduler);
    }

    ahs::api::JsonValue payload = requestToJson(request);
    if (selectedTrial) {
        auto metadata = request.captureMetadata;
        metadata.put("comparison_rr_quantum", ahs::api::JsonValue::makeString(
            std::to_string(request.quantum > 0 ? request.quantum : 2)));
        payload.put("metadata", std::move(metadata));
    }
    const HttpResult http = client.postExperiment(payload.serialize() + "\n");
    ahs::api::JsonValue parsed;
    const ApiFailure failure = extractApiError(http, parsed);
    if (failure) {
        printApiError(failure);
        return failure.code == "validation_failed" ? 3 : 2;
    }

    if (selectedTrial) {
        for (const auto* field : {"mode", "scheduler", "core_count", "quantum", "workload", "execution"}) {
            if (!parsed.find(field) || !selectedTrial->find(field) ||
                parsed.find(field)->serialize() != selectedTrial->find(field)->serialize()) {
                std::cerr << "Final execution diverged from the winning trial.\n";
                return 2;
            }
        }
    }
    if (!saveRequest(config, request) || !saveResult(config, http.body)) {
        invalidateResult(config);
        std::cerr << "STATE ERROR: the API saved experiment "
                  << stringOf(at(parsed, {"experiment_id"}), "(unknown ID)")
                  << " but the local terminal state could not be saved.\n";
        return 2;
    }

    if (flagBool(args, "json")) {
        std::cout << http.body;
        return 0;
    }

    printExperimentSummary(parsed);

    const ahs::api::JsonValue* execution = at(parsed, {"execution"});
    if (execution != nullptr && !boolOf(at(*execution, {"skipped"}))) {
        const ahs::api::JsonValue* events = at(*execution, {"events"});
        if (events != nullptr && events->isArray()) {
            std::cout << std::endl;
            std::cout << "Recorded events : " << events->size() << std::endl;
            std::cout << "Use 'ahsctl trace' for the operator event log or "
                         "'ahsctl replay'"
                      << std::endl;
            std::cout << "to replay the recorded sequence deterministically."
                      << std::endl;
        }
    }
    return 0;
}

int commandExperimentStatus(const Config& config) {
    std::string document;
    if (!loadResult(config, document)) {
        std::cout << "NO RECORDED EXPERIMENT" << std::endl;
        std::cout << "Run 'ahsctl experiment run' first." << std::endl;
        return 1;
    }
    ahs::api::JsonValue parsed;
    ahs::api::JsonParseError parseError;
    if (!ahs::api::parseJson(document, parsed, parseError)) {
        std::cout << "RECORDED RESULT CORRUPT" << std::endl;
        std::cout << "Delete " << pathOf(config, "result.json") << " and rerun."
                  << std::endl;
        return 1;
    }
    printExperimentSummary(parsed);
    return 0;
}

// ---------------------------------------------------------------------------
// cores status / queue status (authoritative per-core + queue data)
// ---------------------------------------------------------------------------

int commandCoresStatus(const Config& config) {
    std::string document;
    if (!loadResult(config, document)) {
        std::cout << "NO RECORDED EXPERIMENT" << std::endl;
        return 1;
    }
    ahs::api::JsonValue parsed;
    ahs::api::JsonParseError parseError;
    if (!ahs::api::parseJson(document, parsed, parseError)) {
        std::cout << "RECORDED RESULT CORRUPT" << std::endl;
        return 1;
    }
    const ahs::api::JsonValue* execution = at(parsed, {"execution"});
    if (execution == nullptr || boolOf(at(*execution, {"skipped"}))) {
        std::cout << "CORE STATUS" << std::endl;
        line();
        std::cout << "(execution was skipped; no per-core data)" << std::endl;
        return 0;
    }

    std::cout << "CORE STATUS" << std::endl;
    line();
    std::cout << "SIMULATED ENGINE CPU ACTIVITY (busy/idle time, not host "
                 "CPU usage)"
              << std::endl;
    const ahs::api::JsonValue* perCore = at(*execution, {"per_core"});
    if (perCore == nullptr || !perCore->isArray()) {
        std::cout << "(no per-core metrics in the recorded document)"
                  << std::endl;
        return 0;
    }
    for (const ahs::api::JsonValue& core : *perCore->asArray()) {
        const long long coreId = intOf(at(core, {"core"}));
        const long long busy = intOf(at(core, {"busy"}));
        const long long idle = intOf(at(core, {"idle"}));
        const long long tasks = intOf(at(core, {"tasks"}));
        const long long switches = intOf(at(core, {"context_switches"}));
        const long long preemptions = intOf(at(core, {"preemptions"}));
        const long long migrations = intOf(at(core, {"migrations"}));
        const long long steals = intOf(at(core, {"steals"}));
        std::cout << "Core " << coreId << std::endl;
        std::cout << "  State        : "
                  << (busy > 0 ? "EXECUTED" : "IDLE") << std::endl;
        std::cout << "  Distinct tasks: " << tasks << std::endl;
        std::cout << "  Busy         : " << busy << std::endl;
        std::cout << "  Idle         : " << idle << std::endl;
        std::cout << "  Utilization  : "
                  << pct(doubleOf(at(core, {"utilization"}))) << std::endl;
        std::cout << "  Switches     : " << switches << std::endl;
        std::cout << "  Preemptions  : " << preemptions << std::endl;
        std::cout << "  Migrations   : " << migrations << std::endl;
        std::cout << "  Steals       : " << steals << std::endl;
        std::cout << "  (current task is not recorded by the batch engine)"
                  << std::endl;
    }
    return 0;
}

int commandQueueStatus(const Config& config) {
    std::string document;
    if (!loadResult(config, document)) {
        std::cout << "NO RECORDED EXPERIMENT" << std::endl;
        return 1;
    }
    ahs::api::JsonValue parsed;
    ahs::api::JsonParseError parseError;
    if (!ahs::api::parseJson(document, parsed, parseError)) {
        std::cout << "RECORDED RESULT CORRUPT" << std::endl;
        return 1;
    }
    const ahs::api::JsonValue* execution = at(parsed, {"execution"});
    if (execution == nullptr) {
        std::cout << "QUEUE STATUS" << std::endl;
        line();
        std::cout << "(no execution data)" << std::endl;
        return 0;
    }
    std::cout << "QUEUE STATUS" << std::endl;
    line();
    const ahs::api::JsonValue* queue = at(*execution, {"queue"});
    if (queue == nullptr) {
        std::cout << "Mode      : (not provided for this run)" << std::endl;
    } else {
        std::cout << "Mode      : " << stringOf(at(*queue, {"mode"}))
                  << std::endl;
        std::cout << "Max ready : " << intOf(at(*queue, {"max_ready"}))
                  << std::endl;
        std::cout << "Enqueues  : "
                  << intOf(at(*queue, {"successful_enqueues"})) << std::endl;
    }
    const ahs::api::JsonValue* counts = at(*execution, {"event_counts"});
    if (counts != nullptr) {
        std::cout << "Events    :"
                  << std::endl;
        for (const std::string& key : counts->keys()) {
            std::cout << "  " << key << " " << intOf(counts->find(key))
                      << std::endl;
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// trace / trace task / replay (recorded events)
// ---------------------------------------------------------------------------

const ahs::api::JsonValue* recordedEvents(const ahs::api::JsonValue& parsed) {
    const ahs::api::JsonValue* execution = at(parsed, {"execution"});
    if (execution == nullptr) {
        return nullptr;
    }
    const ahs::api::JsonValue* events = at(*execution, {"events"});
    if (events == nullptr || !events->isArray()) {
        return nullptr;
    }
    return events;
}

void printEvent(const ahs::api::JsonValue& event, long long sequence) {
    std::cout << "sequence=" << sequence << std::endl;
    std::cout << "type=" << eventTypeName(stringOf(at(event, {"type"})))
              << std::endl;
    const long long task = intOf(at(event, {"task"}), -1);
    if (task >= 0) {
        std::cout << "task=" << taskLabel(task) << std::endl;
    }
    std::cout << "time=" << intOf(at(event, {"time"})) << std::endl;
    const auto policy = stringOf(at(event, {"dispatch_policy"}));
    if (!policy.empty()) std::cout << "dispatch_policy=" << policy << '\n';
    const long long core = intOf(at(event, {"core"}), -1);
    if (core >= 0) {
        std::cout << "source_core=" << core << std::endl;
    }
    const long long target = intOf(at(event, {"target_core"}), -1);
    if (target >= 0) {
        std::cout << "target_core=" << target << std::endl;
    }
    std::cout << std::endl;
}

int commandTrace(const Config& config, const Args& args) {
    std::string document;
    if (!loadResult(config, document)) {
        std::cout << "NO RECORDED EXPERIMENT" << std::endl;
        return 1;
    }
    ahs::api::JsonValue parsed;
    ahs::api::JsonParseError parseError;
    if (!ahs::api::parseJson(document, parsed, parseError)) {
        std::cout << "RECORDED RESULT CORRUPT" << std::endl;
        return 1;
    }
    const ahs::api::JsonValue* events = recordedEvents(parsed);
    std::cout << "TRACE" << std::endl;
    line();
    std::cout << "Experiment : " << stringOf(at(parsed, {"experiment_id"}))
              << std::endl;
    if (events == nullptr) {
        std::cout << "Recorded events: none (the API did not provide a "
                     "trace for this run)"
                  << std::endl;
        return 0;
    }
    std::cout << "Recorded events: " << events->size()
              << " (authoritative engine trace)" << std::endl;
    line();

    std::vector<const ahs::api::JsonValue*> tail;
    for (const ahs::api::JsonValue& event : *events->asArray()) {
        tail.push_back(&event);
    }
    const auto tailN = args.flagInt("tail");
    if (tailN.has_value() && *tailN > 0 &&
        static_cast<std::size_t>(*tailN) < tail.size()) {
        tail.erase(tail.begin(),
                   tail.begin() + (tail.size() - static_cast<std::size_t>(*tailN)));
    }
    for (std::size_t i = 0; i < tail.size(); ++i) {
        printEvent(*tail[i], static_cast<long long>(i));
    }
    return 0;
}

int commandTraceTask(const Config& config, long long taskId) {
    std::string document;
    if (!loadResult(config, document)) {
        std::cout << "NO RECORDED EXPERIMENT" << std::endl;
        return 1;
    }
    ahs::api::JsonValue parsed;
    ahs::api::JsonParseError parseError;
    if (!ahs::api::parseJson(document, parsed, parseError)) {
        std::cout << "RECORDED RESULT CORRUPT" << std::endl;
        return 1;
    }
    const ahs::api::JsonValue* events = recordedEvents(parsed);
    std::cout << "TRACE TASK " << taskLabel(taskId) << std::endl;
    line();
    std::cout << "Experiment : " << stringOf(at(parsed, {"experiment_id"}))
              << std::endl;
    if (events == nullptr) {
        std::cout << "Recorded events: none" << std::endl;
        return 0;
    }
    long long matched = 0;
    for (const ahs::api::JsonValue& event : *events->asArray()) {
        const long long task = intOf(at(event, {"task"}), -1);
        if (task < 0 || task != taskId) {
            continue;
        }
        printEvent(event, matched + 1);
        ++matched;
    }
    if (matched == 0) {
        std::cout << "No recorded events reference " << taskLabel(taskId)
                  << "." << std::endl;
    }
    return 0;
}

int commandReplay(const Config& config, const Args& args) {
    std::string document;
    if (!loadResult(config, document)) {
        std::cout << "NO RECORDED EXPERIMENT" << std::endl;
        return 1;
    }
    ahs::api::JsonValue parsed;
    ahs::api::JsonParseError parseError;
    if (!ahs::api::parseJson(document, parsed, parseError)) {
        std::cout << "RECORDED RESULT CORRUPT" << std::endl;
        return 1;
    }
    const ahs::api::JsonValue* events = recordedEvents(parsed);
    const std::string experimentId = stringOf(at(parsed, {"experiment_id"}));

    std::cout << "AHS-RTOS REPLAY" << std::endl;
    line();
    std::cout << "Experiment : " << (experimentId.empty() ? "-" : experimentId)
              << std::endl;
    std::cout << "Mode       : recorded-result replay (the engine is NOT "
                 "re-run)"
                  << std::endl;
    if (events == nullptr) {
        std::cout << "Recorded events: none" << std::endl;
        return 0;
    }
    const auto step = args.flagInt("step");
    std::size_t limit = events->size();
    if (step.has_value() && *step > 0) {
        limit = std::min(limit, static_cast<std::size_t>(*step));
    }
    std::cout << "Events     : " << events->size() << " (replaying "
              << limit << ")" << std::endl;
    line();
    for (std::size_t i = 0; i < limit; ++i) {
        const ahs::api::JsonValue& event = (*events->asArray())[i];
        std::cout << "T=" << intOf(at(event, {"time"})) << "  "
                  << eventTypeName(stringOf(at(event, {"type"})));
        const long long task = intOf(at(event, {"task"}), -1);
        if (task >= 0) {
            std::cout << "  " << taskLabel(task);
        }
        const long long core = intOf(at(event, {"core"}), -1);
        const long long target = intOf(at(event, {"target_core"}), -1);
        if (core >= 0) {
            std::cout << "  core " << core;
        }
        if (target >= 0) {
            std::cout << " -> " << target;
        }
        std::cout << std::endl;
    }
    std::cout << std::endl;
    std::cout << "Deterministic: the same recorded result document always "
                 "replays this exact sequence."
              << std::endl;
    return 0;
}

// ---------------------------------------------------------------------------
// compare (real engine runs, deterministic engine ranking)
// ---------------------------------------------------------------------------

int commandCompare(const Config& config, HttpClient& client,
                   const Args& args) {
    const auto schedulersSpec = args.flag("schedulers");
    std::vector<std::string> schedulers;
    if (!schedulersSpec.has_value()) {
        for (const ahs::app::SchedulerDescriptor& entry :
             ahs::app::comparisonSchedulers()) {
            schedulers.push_back(entry.id);
        }
    } else {
        std::size_t begin = 0;
        while (begin <= schedulersSpec->size()) {
            const std::size_t comma = schedulersSpec->find(',', begin);
            const std::string part =
                schedulersSpec->substr(begin, comma == std::string::npos
                                                    ? std::string::npos
                                                    : comma - begin);
            if (!part.empty()) {
                schedulers.push_back(part);
            }
            if (comma == std::string::npos) {
                break;
            }
            begin = comma + 1;
        }
    }
    if (schedulers.size() < 2) {
        std::cout << "compare requires at least two schedulers" << std::endl;
        return 1;
    }

    StagedRequest request;
    loadRequest(config, request);
    if (!applyComparisonSettings(args, request)) return 1;
    const long long cores =
        request.cores > 0 ? request.cores : 2;

    std::cout << "SCHEDULER COMPARISON" << std::endl;
    line();
    std::cout << "Workload  : " << request.tasks.size() << " staged task(s)"
              << std::endl;
    std::cout << "Cores     : " << cores << " (identical for every run)"
              << std::endl;

    auto runner = [&](const std::string& scheduler, long long runCores) {
        StagedRequest run = request;
        run.scheduler = ctl::apiSchedulerId(scheduler);
        run.cores = runCores;
        const ahs::api::JsonValue payload = requestToJson(run);
        const HttpResult http =
            client.compareRun(payload.serialize() + "\n");
        ahs::api::JsonValue parsed;
        const ApiFailure failure = extractApiError(http, parsed);
        report::ApiRunResult result;
        result.ok = !failure;
        result.status = failure.status;
        result.transportError = failure.error;
        result.code = failure.code;
        result.field = failure.field;
        if (result.ok) {
            result.document = parsed;
        }
        return result;
    };

    const std::vector<report::ComparisonRow> rows =
        report::buildComparison(runner, schedulers, cores, std::cout, false);
    report::printComparisonOutcome(rows, std::cout);
    return 0;
}

// ---------------------------------------------------------------------------
// report (master terminal demonstration)
// ---------------------------------------------------------------------------

int commandReport(const Config& config, HttpClient& client,
                  const Args& args) {
    std::string document;
    if (!loadResult(config, document)) {
        std::cout << "NO RECORDED EXPERIMENT" << std::endl;
        std::cout << "Run 'ahsctl experiment run' first, then 'ahsctl "
                     "report'."
                  << std::endl;
        return 1;
    }
    ahs::api::JsonValue parsed;
    ahs::api::JsonParseError parseError;
    if (!ahs::api::parseJson(document, parsed, parseError)) {
        std::cout << "RECORDED RESULT CORRUPT" << std::endl;
        std::cout << "Delete " << pathOf(config, "result.json")
                  << " and rerun." << std::endl;
        return 1;
    }

    StagedRequest currentRequest;
    if (!loadRequest(config, currentRequest) || currentRequest.tasks.empty()) {
        std::cout << "NO CURRENT EXPERIMENT RESULT" << std::endl;
        std::cout << "Reason : the staged task request is empty or unavailable."
                  << std::endl;
        std::cout << "The stored result was not displayed." << std::endl;
        return 1;
    }
    if (!resultMatchesRequest(currentRequest, parsed)) {
        std::cout << "STALE EXPERIMENT RESULT" << std::endl;
        std::cout << "Reason : the stored result does not match the current staged request."
                  << std::endl;
        std::cout << "The previous result was not displayed." << std::endl;
        std::cout << "Run 'ahsctl experiment run' to create a current authoritative result."
                  << std::endl;
        invalidateResult(config);
        return 1;
    }

    // REPORT ELIGIBILITY GATE - nothing renders unless the recorded document
    // is eligible for a full report (engine accepted the request, the
    // scheduler ran, the required engine capabilities exist, the workload is
    // non-empty, and real-time periods are positive).
    const std::string gateFailure = report::reportEligibilityFailure(parsed);
    if (!gateFailure.empty()) {
        std::cout << "REPORT ELIGIBILITY REJECTED" << std::endl;
        line();
        std::cout << "Reason : " << gateFailure << "." << std::endl;
        std::cout << "Remedy : run 'ahsctl experiment run' with the current "
                     "staged request"
                  << std::endl;
        std::cout << "         to record an eligible authoritative result."
                  << std::endl;
        return 3;
    }

    std::vector<report::ComparisonRow> comparisonRows;
    const auto schedulersSpec = args.flag("compare");
    {
        std::vector<std::string> schedulers;
        if (!schedulersSpec.has_value()) {
            for (const ahs::app::SchedulerDescriptor& entry :
                 ahs::app::comparisonSchedulers()) {
                schedulers.push_back(entry.id);
            }
        } else {
        std::size_t begin = 0;
        while (begin <= schedulersSpec->size()) {
            const std::size_t comma = schedulersSpec->find(',', begin);
            const std::string part =
                schedulersSpec->substr(begin,
                                       comma == std::string::npos
                                           ? std::string::npos
                                           : comma - begin);
            if (!part.empty()) {
                schedulers.push_back(part);
            }
            if (comma == std::string::npos) {
                break;
            }
            begin = comma + 1;
        }
        if (schedulers.size() < 2) {
            std::cout << "report --compare requires at least two schedulers"
                      << std::endl;
            return 1;
        }
        }

        StagedRequest request = currentRequest;
        if (!applyComparisonSettings(args, request)) return 1;
        const long long cores = request.cores > 0 ? request.cores : 2;

        auto runner = [&](const std::string& scheduler, long long runCores) {
            StagedRequest run = request;
            run.scheduler = ctl::apiSchedulerId(scheduler);
            run.cores = runCores;
            const ahs::api::JsonValue payload = requestToJson(run);
            const HttpResult http =
                client.compareRun(payload.serialize() + "\n");
            ahs::api::JsonValue parsedCopy;
            const ApiFailure failure = extractApiError(http, parsedCopy);
            report::ApiRunResult result;
            result.ok = !failure;
            result.status = failure.status;
            result.transportError = failure.error;
            result.code = failure.code;
            result.field = failure.field;
            if (result.ok) {
                result.document = parsedCopy;
            }
            return result;
        };

        std::cout << "Measured comparison on " << cores << " core(s), configurable RR quantum "
                  << (request.quantum > 0 ? request.quantum : 2) << ". Recorded execution used "
                  << intOf(at(parsed, {"core_count"})) << " core(s).\n";
        comparisonRows = report::buildComparison(runner, schedulers, cores,
                                                 std::cout, true);
    }

    report::renderReport(parsed, comparisonRows);
    return 0;
}

// ---------------------------------------------------------------------------
// Phase 24: version and experiment integrity (reproducibility)
// ---------------------------------------------------------------------------

int commandVersion(const Config& config) {
    (void)config;
    auto sw = ahs::reproducibility::SoftwareIdentity::current();
    std::cout << "AHS-RTOS VERSION" << std::endl;
    std::cout << "ProjectVersion : " << sw.projectVersion << std::endl;
    std::cout << "GitCommit      : " << sw.gitCommit << std::endl;
    std::cout << "BuildType      : " << sw.buildType << std::endl;
    std::cout << "Compiler       : " << sw.compiler << std::endl;
    std::cout << "CppStandard    : " << sw.cppStandard << std::endl;
    std::cout << "OS             : " << sw.os << std::endl;
    std::cout << "SchemaVersion  : " << ahs::reproducibility::kManifestSchemaVersion << std::endl;
    std::cout << "API            : 24" << std::endl;
    return 0;
}

int commandExperimentList(const Config& config) {
    HttpClient client(config);
    const auto response = client.getExperimentList();
    if (response.connected) {
        JsonValue doc;
        if (const auto failure = extractApiError(response, doc); failure) {
            return printApiError(failure);
        }
        const auto* ids = doc.find("experiments");
        if (!ids || !ids->isArray()) {
            std::cerr << "The API did not return an experiment list.\n";
            return 2;
        }
        std::cout << "EXPERIMENTS (" << ids->size() << ") (API)\n";
        for (const auto& id : *ids->asArray()) std::cout << "  " << stringOf(&id) << '\n';
        if (ids->size() == 0) std::cout << "(no stored experiments)\n";
        return 0;
    }
    ahs::reproducibility::ExperimentStore store("experiments");
    const auto ids = store.listIds();
    std::cout << "EXPERIMENTS (" << ids.size() << ") (offline local store)\n";
    if (ids.empty()) {
        std::cout << "(no stored experiments)" << std::endl;
        std::cout << "Run 'ahsctl experiment run' to create one." << std::endl;
        return 0;
    }
    for (auto& id : ids) {
        auto manifestOpt = store.loadManifest(id);
        if (manifestOpt.has_value()) {
            std::cout << "  " << id << "  scheduler=" << manifestOpt->scheduler << " cores=" << manifestOpt->coreCount << " time=" << manifestOpt->totalTime << " validated=" << (manifestOpt->validated ? "YES" : "NO") << std::endl;
        } else {
            std::cout << "  " << id << "  (corrupted)" << std::endl;
        }
    }
    return 0;
}

int commandExperimentShow(const Config& config, const std::string& id) {
    HttpClient client(config);
    const auto response = client.getExperiment(id, "/manifest");
    std::optional<ahs::reproducibility::ExperimentManifest> manifestOpt;
    if (response.connected) {
        JsonValue doc;
        if (const auto failure = extractApiError(response, doc); failure) {
            return printApiError(failure);
        }
        manifestOpt = ahs::reproducibility::ExperimentManifest::fromJson(response.body);
    } else {
        ahs::reproducibility::ExperimentStore store("experiments");
        if (!store.exists(id)) {
            std::cout << "Experiment '" << id << "' not found in the offline local store.\n";
            return 1;
        }
        std::string details;
        if (store.isCorrupted(id) || store.isStale(id, details)) {
            std::cout << "Cannot read local experiment '" << id << "': "
                      << (details.empty() ? "stored experiment is corrupted" : details) << '\n';
            return 1;
        }
        manifestOpt = store.loadManifest(id);
    }
    if (!manifestOpt || manifestOpt->identity.experimentId != id) {
        std::cout << "Failed to load manifest for '" << id << "'." << std::endl;
        return 1;
    }
    auto& m = *manifestOpt;
    std::cout << "EXPERIMENT " << m.identity.experimentId << std::endl;
    std::cout << "  Source        : " << (response.connected ? "API" : "offline local store") << '\n';
    std::cout << "  ConfigHash     : " << m.identity.configHash << std::endl;
    std::cout << "  WorkloadHash   : " << m.workloadHash << std::endl;
    std::cout << "  ResultHash     : " << m.resultHash << std::endl;
    std::cout << "  Scheduler      : " << m.scheduler << " cores=" << m.coreCount << std::endl;
    std::cout << "  TotalTime      : " << m.totalTime << " busy=" << m.busyTime << " idle=" << m.idleTime << std::endl;
    std::cout << "  Validated      : " << (m.validated ? "YES" : "NO") << std::endl;
    if (!m.validationErrors.empty()) {
        for (auto& e : m.validationErrors) std::cout << "    - " << e << std::endl;
    }
    std::cout << "  Software       : " << m.software.projectVersion << " " << m.software.gitCommit << " " << m.software.compiler << std::endl;
    std::cout << "  CreatedAt      : " << m.createdAt << std::endl;
    if (!m.canonicalRequest.empty()) {
        std::cout << "  Request canonical: " << m.canonicalRequest.substr(0, 80) << (m.canonicalRequest.size()>80?"...":"") << std::endl;
    }
    return 0;
}

int commandExperimentValidate(const Config& config, const std::string& id) {
    HttpClient client(config);
    const auto response = client.getExperiment(id, "/result");
    if (response.connected) {
        JsonValue recorded;
        if (const auto failure = extractApiError(response, recorded); failure) {
            return printApiError(failure);
        }
        if (stringOf(recorded.find("experiment_id")) != id) {
            std::cerr << "The API returned a different experiment result.\n";
            return 2;
        }
        JsonValue verdict;
        const auto validation = client.validateExperiment(response.body);
        if (const auto failure = extractApiError(validation, verdict); failure) {
            return printApiError(failure);
        }
        const bool valid = boolOf(verdict.find("valid"));
        std::cout << "VALIDATION " << (valid ? "PASS" : "FAIL") << " for " << id << " (API)\n";
        std::cout << "Verification : " << stringOf(verdict.find("crossValidation"), "-") << '\n';
        if (const auto* errors = verdict.find("errors"); errors && errors->isArray()) {
            for (const auto& error : *errors->asArray()) std::cout << "  - " << stringOf(&error) << '\n';
        }
        return valid ? 0 : 1;
    }
    ahs::reproducibility::ExperimentStore store("experiments");
    if (!store.exists(id)) {
        std::cout << "Experiment '" << id << "' not found." << std::endl;
        return 1;
    }
    auto manifestOpt = store.loadManifest(id);
    auto reqOpt = store.loadRequest(id);
    if (!manifestOpt.has_value() || !reqOpt.has_value()) {
        std::cout << "Failed to load experiment data." << std::endl;
        return 1;
    }

    std::string staleDetails;
    if (store.isStale(id, staleDetails)) {
        std::cout << "VALIDATION FAIL for " << id << std::endl;
        std::cout << "Reason : " << (staleDetails.empty() ? "stored experiment is stale" : staleDetails) << std::endl;
        return 1;
    }

    if (manifestOpt->validated) {
        std::cout << "VALIDATION PASS for " << id << " (offline local store)\n";
        return 0;
    }

    std::cout << "VALIDATION FAIL for " << id << std::endl;
    if (manifestOpt->validationErrors.empty()) {
        std::cout << "Reason : manifest is not marked validated even though the request is fresh" << std::endl;
    } else {
        for (auto& e : manifestOpt->validationErrors) std::cout << "  - " << e << std::endl;
    }
    return 1;
}

int commandExperimentReplay(const Config& config, const std::string& id) {
    HttpClient client(config);
    const auto response = client.replayExperiment(id);
    ahs::reproducibility::ReplayResult res;
    if (response.connected) {
        JsonValue doc;
        if (const auto failure = extractApiError(response, doc); failure) {
            return printApiError(failure);
        }
        if (stringOf(doc.find("experimentId")) != id) {
            std::cerr << "The API returned a different replay result.\n";
            return 2;
        }
        res.success = boolOf(doc.find("success"));
        res.identical = boolOf(doc.find("identical"));
        res.orderedTraceVerified = boolOf(doc.find("orderedTraceVerified"));
        res.error = stringOf(doc.find("error"));
        res.diff = stringOf(doc.find("diff"));
        res.originalResultHash = stringOf(doc.find("originalResultHash"));
        res.replayedManifest.resultHash = stringOf(doc.find("replayedResultHash"));
        res.validation.valid = boolOf(doc.find("validated"));
        if (const auto* errors = doc.find("validationErrors"); errors && errors->isArray()) {
            for (const auto& error : *errors->asArray()) res.validation.errors.push_back(stringOf(&error));
        }
    } else {
        ahs::reproducibility::ExperimentStore store("experiments");
        if (!store.exists(id)) {
            std::cout << "Experiment '" << id << "' not found in the offline local store.\n";
            return 1;
        }
        res = ahs::reproducibility::ReplayService::replay(id, store);
    }
    std::cout << "Experiment replay: " << id
              << (response.connected ? " (API)\n" : " (offline local store)\n");
    std::cout << "Replay success   : " << (res.success ? "YES" : "NO") << std::endl;
    if (!res.error.empty()) std::cout << "Error            : " << res.error << std::endl;
    std::cout << "Identical        : " << (res.identical ? "YES" : "NO") << std::endl;
    std::cout << "Ordered trace    : " << (res.orderedTraceVerified ? "VERIFIED" : "NOT VERIFIED") << std::endl;
    if (!res.diff.empty()) std::cout << "Diff             : " << res.diff << std::endl;
    std::cout << "Validated        : " << (res.validation.valid ? "YES" : "NO") << std::endl;
    for (auto& e : res.validation.errors) std::cout << "  - " << e << std::endl;
    std::cout << "Original hash    : " << res.originalResultHash << std::endl;
    std::cout << "Replayed hash    : " << res.replayedManifest.resultHash << std::endl;
    return (res.success && res.identical && res.validation.valid) ? 0 : 1;
}

// ---------------------------------------------------------------------------
// Dispatch
// ---------------------------------------------------------------------------

int dispatch(const Config& config, const std::string& command,
             const Args& args) {
    const std::string sub =
        args.values.empty() ? "" : args.values[0];

    if (command == "status") {
        HttpClient client(config);
        return commandStatus(config, client);
    }
    if (command == "scheduler" && sub == "list") {
        return commandSchedulerList();
    }
    if (command == "task" && sub == "create") {
        return commandTaskCreate(config, args);
    }
    if (command == "task" && sub == "import") {
        if (args.values.size() != 2) {
            std::cerr << "Usage: AHS-CTL task import <capture.json>\n";
            return 1;
        }
        return commandTaskImport(config, args.values[1]);
    }
    if (command == "task" && sub == "list") {
        return commandTaskList(config);
    }
    if (command == "task" && sub == "clear") {
        return commandTaskClear(config);
    }
    if (command == "workload" && sub == "classify") {
        HttpClient client(config);
        return commandWorkloadClassify(config, client, args);
    }
    if (command == "scheduler" && sub == "analyze") {
        HttpClient client(config);
        return commandSchedulerAnalyze(config, client, args);
    }
    if (command == "experiment" && sub == "run") {
        HttpClient client(config);
        return commandExperimentRun(config, client, args);
    }
    if (command == "experiment" && sub == "status") {
        return commandExperimentStatus(config);
    }
    if (command == "queue" && sub == "status") {
        return commandQueueStatus(config);
    }
    if (command == "cores" && sub == "status") {
        return commandCoresStatus(config);
    }
    if (command == "trace") {
        if (!sub.empty() && sub != "task") {
            std::cout << "unknown trace argument '" << sub << "'" << std::endl;
            return 1;
        }
        if (sub == "task") {
            if (args.values.size() < 2) {
                std::cout << "trace task requires a task id" << std::endl;
                return 1;
            }
            try {
                const long long taskId = std::stoll(args.values[1]);
                return commandTraceTask(config, taskId);
            } catch (...) {
                std::cout << "invalid task id '" << args.values[1] << "'"
                          << std::endl;
                return 1;
            }
        }
        return commandTrace(config, args);
    }
    if (command == "replay") {
        return commandReplay(config, args);
    }
    if (command == "compare") {
        HttpClient client(config);
        return commandCompare(config, client, args);
    }
    if (command == "report") {
        HttpClient client(config);
        return commandReport(config, client, args);
    }
    if (command == "version") {
        return commandVersion(config);
    }
    if (command == "experiment" && sub == "list") {
        return commandExperimentList(config);
    }
    if (command == "experiment" && (sub == "show" || sub == "validate" || sub == "replay")) {
        const std::string id = args.values.size() > 1 ? args.values[1] : "";
        if (id.empty() || id.size() > 64 ||
            id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") != std::string::npos) {
            std::cout << "experiment " << sub << " requires a valid experiment ID\n";
            return 1;
        }
        if (sub == "show") return commandExperimentShow(config, id);
        if (sub == "validate") return commandExperimentValidate(config, id);
        return commandExperimentReplay(config, id);
    }
    if (command == "benchmark") {
        std::vector<std::string> bargs;
        bargs.assign(args.values.begin(), args.values.end());
        for (const auto& [name, value] : args.flags) {
            if (name != "api-url" && name != "state-dir") bargs.push_back("--" + name + "=" + value);
        }
        return ctl::benchmark::handleBenchmark(config, bargs);
    }

    std::cout << "unknown command '" << command << "'" << std::endl;
    std::cout << "Run 'ahsctl' with no arguments for usage." << std::endl;
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    Config config;
    std::vector<std::string> tokens;
    for (int i = 1; i < argc; ++i) {
        tokens.emplace_back(argv[i]);
    }

    if (tokens.size() == 1 &&
        (tokens[0] == "help" || tokens[0] == "--help" || tokens[0] == "-h")) {
        return printUsage();
    }

    Args args;
    if (!parseArgs(tokens, args)) {
        std::cout << "invalid or duplicate option (use --name value or --name=value)"
                  << std::endl;
        return 1;
    }

    if (hasHelpRequest(args)) {
        if (args.values.empty()) {
            return printUsage();
        }
        const std::string command = args.values[0];
        std::string sub;
        if (args.values.size() >= 2) {
            sub = args.values[1];
        }
        return printCommandHelp(command, sub);
    }

    const auto apiUrl = args.flag("api-url");
    if (apiUrl.has_value()) {
        if (!applyApiUrl(*apiUrl, config)) {
            std::cout << "invalid --api-url '" << *apiUrl << "'" << std::endl;
            return 1;
        }
    } else {
        const char* env = std::getenv("AHS_CTL_API_URL");
        std::string fromEnv = env != nullptr ? env : kDefaultApiUrl;
        applyApiUrl(fromEnv, config);
    }
    const auto stateDir = args.flag("state-dir");
    if (stateDir.has_value()) {
        config.stateDir = *stateDir;
    }

    if (args.values.empty()) {
        return printUsage();
    }
    const std::string command = args.values[0];
    if (command == "help" || command == "--help" || command == "-h") {
        return printUsage();
    }

    Args commandArgs;
    commandArgs.values.assign(args.values.begin() + 1, args.values.end());
    for (const auto& flag : args.flags) {
        commandArgs.flags.insert(flag);
    }
    return dispatch(config, command, commandArgs);
}
