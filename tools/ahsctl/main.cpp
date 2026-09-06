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
#include <winsock2.h>
#include <ws2tcpip.h>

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
    if (url.rfind("http://", 0) != 0) {
        return kDefaultApiUrl;
    }
    return url;
}

bool applyApiUrl(const std::string& url, Config& config) {
    const std::string normalized = normalizeUrl(url);
    const std::string prefix = "http://";
    const std::string rest = normalized.substr(prefix.size());
    if (rest.empty()) {
        return false;
    }
    const std::size_t slash = rest.find('/');
    const std::string authority =
        slash == std::string::npos ? rest : rest.substr(0, slash);
    if (authority.empty() || authority.find(':') == std::string::npos) {
        config.host = authority.empty() ? "127.0.0.1" : authority;
        config.port = 8080;
        return !config.host.empty();
    }
    const std::size_t colon = authority.rfind(':');
    config.host = authority.substr(0, colon);
    if (config.host.empty()) {
        config.host = "127.0.0.1";
    }
    try {
        const int parsed = std::stoi(authority.substr(colon + 1));
        if (parsed < 1 || parsed > 65535) {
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
};

class HttpClient {
public:
    explicit HttpClient(const Config& config) : config_(config) {}

    // GET /health
    HttpResult getHealth() { return roundTrip("GET", "/health", ""); }

    // POST /experiments with a JSON body
    HttpResult postExperiment(const std::string& jsonBody) {
        return roundTrip("POST", "/experiments", jsonBody);
    }

private:
    HttpResult roundTrip(const std::string& method, const std::string& path,
                         const std::string& body) {
        HttpResult result;

        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            result.error = "winsock initialization failed";
            return result;
        }

        const SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock == INVALID_SOCKET) {
            result.error = "socket creation failed";
            WSACleanup();
            return result;
        }

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(config_.port);
        if (inet_pton(AF_INET, config_.host.c_str(), &address.sin_addr) != 1) {
            const hostent* host = gethostbyname(config_.host.c_str());
            if (host == nullptr || host->h_addr_list[0] == nullptr) {
                closesocket(sock);
                WSACleanup();
                result.error = "cannot resolve host '" + config_.host + "'";
                return result;
            }
            std::memcpy(&address.sin_addr, host->h_addr_list[0],
                        sizeof(address.sin_addr));
        }

        if (connect(sock, reinterpret_cast<sockaddr*>(&address),
                    sizeof(address)) == SOCKET_ERROR) {
            result.error = "connection refused by " + config_.host + ":" +
                           std::to_string(config_.port) +
                           " (is the AHS-RTOS-API server running?)";
            closesocket(sock);
            WSACleanup();
            return result;
        }

        int timeoutMs = 60000;
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&timeoutMs),
                   sizeof(timeoutMs));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO,
                   reinterpret_cast<const char*>(&timeoutMs),
                   sizeof(timeoutMs));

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
            const int rc = send(sock, wire.data() + sent,
                                static_cast<int>(wire.size() - sent), 0);
            if (rc == SOCKET_ERROR || rc == 0) {
                result.error = "request send failed";
                closesocket(sock);
                WSACleanup();
                return result;
            }
            sent += static_cast<std::size_t>(rc);
        }

        std::string response;
        char buffer[16384];
        for (;;) {
            const int rc = recv(sock, buffer, sizeof(buffer), 0);
            if (rc == SOCKET_ERROR || rc == 0) {
                break;
            }
            response.append(buffer, static_cast<std::size_t>(rc));
        }
        closesocket(sock);
        WSACleanup();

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
};

struct StagedRequest {
    std::string scheduler = "phase17";
    long long cores = 2;
    long long quantum = 0;  // only meaningful for "rr"
    std::string experimentName;
    std::vector<TaskSpec> tasks;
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
    for (const ahs::api::JsonValue& phaseJson : *phases) {
        const ahs::api::JsonValue* typeJson = phaseJson.find("type");
        const ahs::api::JsonValue* durationJson = phaseJson.find("duration");
        const std::string* type = typeJson != nullptr ? typeJson->asString()
                                                      : nullptr;
        const auto duration =
            durationJson != nullptr ? durationJson->asInteger()
                                    : std::optional<long long>{};
        if (type == nullptr || !duration.has_value() ||
            (*type != "cpu" && *type != "io")) {
            return false;
        }
        Phase phase;
        phase.type = *type;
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
                                            : std::optional<long long>{};
    const auto quantum = quantumJson != nullptr ? quantumJson->asInteger()
                                                : std::optional<long long>{};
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
        canonicalSchedulerId(stringOf(at(result, {"scheduler"})));
    const std::string requestedScheduler =
        canonicalSchedulerId(request.scheduler);
    const long long resultCores = intOf(at(result, {"core_count"}), -1);
    if (resultScheduler != requestedScheduler || resultCores != request.cores) {
        return false;
    }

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
            intOf(found->find("wcet"), -1) != expected.wcet) {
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
            return std::stoll(*value);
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
            if (equals != std::string::npos) {
                args.flags[body.substr(0, equals)] = body.substr(equals + 1);
            } else if (body == "json" || body == "help" || body == "remote") {
                args.flags[body] = "true";
            } else {
                if (i + 1 >= tokens.size()) {
                    return false;
                }
                args.flags[body] = tokens[++i];
            }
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
        try {
            phase.duration = std::stoll(part.substr(colon + 1));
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
        << "      [--period N] [--wcet N]\n"
        << "      --phases cpu:X,io:Y,...  or  --cpu X --io Y\n"
        << "  task list                    list staged tasks\n"
        << "  task clear                   remove all staged tasks\n"
        << "  workload classify            engine WorkloadClassifier result\n"
        << "  scheduler analyze            EDF / Rate Monotonic / G-EDF + recommendation\n"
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
        << "  compare --schedulers a,b,c   same workload across schedulers\n"
        << "      [--cores N]\n"
        << "  report [--compare a,b,c]     master terminal demonstration of\n"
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
        std::cout << "Usage: ahsctl experiment run [--scheduler S] [--cores N] [--name NAME] [--quantum Q] [--json]\n"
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
    explicit operator bool() const { return !error.empty() || status == 0; }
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
    if (!http.error.empty() ||
        !ahs::api::parseJson(http.body, parsed, parseError)) {
        return failure;
    }
    const ahs::api::JsonValue* error = at(parsed, {"error"});
    if (error == nullptr) {
        return failure;
    }
    failure.code = stringOf(at(*error, {"code"}));
    failure.field = stringOf(at(*error, {"field"}));
    failure.message = stringOf(at(*error, {"message"}));
    // A valid JSON error envelope is still a failure: mark it so the
    // caller's bool() test triggers and a non-zero exit code is returned.
    failure.error = "api error";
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
    const std::string scheduler = stringOf(at(doc, {"scheduler"}));
    const long long cores = intOf(at(doc, {"core_count"}));
    const ahs::api::JsonValue* execution = at(doc, {"execution"});
    const bool skipped = execution != nullptr &&
                         at(*execution, {"skipped"}) != nullptr &&
                         boolOf(at(*execution, {"skipped"}));

    std::cout << "AHS-RTOS ENGINE" << std::endl;
    line();
    std::cout << "Experiment : " << (experimentId.empty() ? "-" : experimentId)
              << std::endl;
    std::cout << "Scheduler  : " << (scheduler.empty() ? "-" : scheduler)
              << std::endl;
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
        ahs::app::publicSchedulers();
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
    task.period = args.flagInt("period").value_or(0);
    task.wcet = args.flagInt("wcet").value_or(0);

    const auto phasesSpec = args.flag("phases");
    const auto cpu = args.flagInt("cpu");
    const auto io = args.flagInt("io");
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
    std::cout << "WCET       : " << task.wcet << std::endl;
    std::cout << "CPU Demand : " << cpuDemand(task) << std::endl;
    std::cout << "I/O Demand : " << ioDemand(task) << std::endl;

    std::vector<std::string> parts;
    for (const Phase& phase : task.phases) {
        parts.push_back(phase.type + ":" + std::to_string(phase.duration));
    }
    std::cout << "Phases     : " << joined(parts, " ") << std::endl;
    return 0;
}

int commandTaskList(const Config& config) {
    StagedRequest request;
    loadRequest(config, request);
    std::cout << "TASK POOL (staged)" << std::endl;
    line();
    if (request.tasks.empty()) {
        std::cout << "(no staged tasks)" << std::endl;
        std::cout << "Staged request: scheduler=" << request.scheduler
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
    std::cout << "Staged request: scheduler=" << request.scheduler
              << " cores=" << request.cores << " tasks="
              << request.tasks.size() << std::endl;
    return 0;
}

int commandTaskClear(const Config& config) {
    StagedRequest request;
    loadRequest(config, request);
    request.tasks.clear();
    if (!saveRequest(config, request)) {
        std::cout << "STATE ERROR: could not write the session request."
                  << std::endl;
        return 1;
    }
    invalidateResult(config);
    std::cout << "TASK POOL CLEARED" << std::endl;
    std::cout << "Scheduler : " << request.scheduler << std::endl;
    std::cout << "Cores     : " << request.cores << std::endl;
    return 0;
}

// ---------------------------------------------------------------------------
// Workload classification and scheduler analysis (both engine-produced)
// ---------------------------------------------------------------------------

// Runs the staged request once with the given scheduler (and optional
// override), storing nothing; returns the parsed document.
std::optional<ahs::api::JsonValue> runOnce(const Config& config,
                                           HttpClient& client,
                                           const std::string& scheduler,
                                           long long cores) {
    StagedRequest request;
    loadRequest(config, request);
    request.scheduler = scheduler;
    request.cores = cores;
    const ahs::api::JsonValue payload = requestToJson(request);
    const HttpResult http =
        client.postExperiment(payload.serialize() + "\n");
    ahs::api::JsonValue parsed;
    const ApiFailure failure = extractApiError(http, parsed);
    if (failure) {
        printApiError(failure);
        return std::nullopt;
    }
    return parsed;
}

int commandWorkloadClassify(const Config& config, HttpClient& client) {
    const auto result = runOnce(config, client, "adaptive", 1);
    if (!result.has_value()) {
        return 2;
    }
    const ahs::api::JsonValue& doc = *result;
    const ahs::api::JsonValue* classification =
        at(doc, {"adaptive", "classification"});
    if (classification == nullptr || !boolOf(at(*classification, {"valid"}))) {
        std::cout << "WORKLOAD CLASSIFICATION" << std::endl;
        line();
        std::cout << "No classification was returned by the engine:"
                  << std::endl;
        std::cout << stringOf(at(doc, {"adaptive", "classification", "valid"}),
                              "n/a")
                  << std::endl;
        return 0;
    }
    std::cout << "WORKLOAD CLASSIFICATION" << std::endl;
    line();
    std::cout << "Experiment  : "
              << stringOf(at(doc, {"experiment_id"})) << std::endl;
    std::cout << "Class       : "
              << stringOf(at(*classification, {"type"})) << std::endl;
    std::cout << "Compute mix : "
              << pct(doubleOf(at(*classification, {"compute_mix"})))
              << std::endl;
    std::cout << "Utilization : "
              << pct(doubleOf(at(*classification, {"utilization"})))
              << std::endl;
    std::cout << "CPU demand  : "
              << intOf(at(doc, {"workload", "cpu_demand"})) << std::endl;
    std::cout << "I/O demand  : "
              << intOf(at(doc, {"workload", "io_demand"})) << std::endl;

    std::cout << "Real-time   : "
              << (boolOf(at(*classification, {"real_time_present"}))
                      ? "present"
                      : "not present")
              << std::endl;
    std::cout << "Periodic    : "
              << (boolOf(at(*classification, {"periodic_present"}))
                      ? "present"
                      : "not present")
              << std::endl;

    const ahs::api::JsonValue* recommendation =
        at(doc, {"adaptive", "recommendation"});
    if (recommendation != nullptr &&
        !stringOf(at(*recommendation, {"scheduler"})).empty()) {
        std::cout << std::endl;
        std::cout << "RECOMMENDED : "
                  << stringOf(at(*recommendation, {"scheduler"})) << std::endl;
        std::cout << "Reason      : "
                  << stringOf(at(*recommendation, {"reason"})) << std::endl;
    }
    return 0;
}

bool schedulerRequiresPositivePeriods(const std::string& scheduler) {
    // Schedulers/commands that perform real-time schedulability analysis
    // require positive periods on periodic tasks.
    if (scheduler == "adaptive" || scheduler == "phase16" ||
        scheduler == "phase17" || scheduler == "edf" || scheduler == "rm" ||
        scheduler == "gedf" || scheduler == "g-edf" ||
        scheduler == "global-edf") {
        return true;
    }
    return false;
}

int commandSchedulerAnalyze(const Config& config, HttpClient& client) {
    StagedRequest request;
    loadRequest(config, request);
    const long long cores =
        request.cores > 0 ? request.cores : 2;

    // For analyzer-only analysis, enforce positive periods on periodic tasks
    if (schedulerRequiresPositivePeriods("adaptive") ||
        schedulerRequiresPositivePeriods("phase17")) {
        bool bad = false;
        for (const TaskSpec& t : request.tasks) {
            if (t.period <= 0) {
                bad = true;
                break;
            }
        }
        if (bad) {
            std::cout << "ANALYSIS REJECTED" << std::endl;
            std::cout << "Reason : Real-time schedulability analysis requires period > 0 for all tasks." << std::endl;
            std::cout << "Hint   : use 'ahsctl task list' and 'ahsctl task create --period N' to fix tasks." << std::endl;
            return 3;
        }
    }

    const auto adaptive = runOnce(config, client, "adaptive", cores);
    const auto phase17 = runOnce(config, client, "phase17", cores);
    if (!adaptive.has_value() || !phase17.has_value()) {
        return 2;
    }

    std::cout << "SCHEDULER ANALYSIS" << std::endl;
    line();
    const ahs::api::JsonValue* analysis = at(*adaptive, {"analysis"});
    if (analysis != nullptr) {
        for (const char* name : {"edf", "rm"}) {
            const ahs::api::JsonValue* candidate = at(*analysis, {name});
            if (candidate == nullptr) {
                continue;
            }
            std::cout << std::string(name) << std::endl;
            std::cout << "  Status    : "
                      << stringOf(at(*candidate, {"status"})) << std::endl;
            std::cout << "  Reason    : "
                      << stringOf(at(*candidate, {"reason"})) << std::endl;
            std::cout << "  Utilization: "
                      << std::fixed << std::setprecision(3)
                      << doubleOf(at(*candidate, {"utilization"}))
                      << std::defaultfloat << std::endl;
        }
    }
    const ahs::api::JsonValue* gedf =
        at(*phase17, {"analysis", "gedf"});
    if (gedf != nullptr) {
        std::cout << "G-EDF (global EDF, " << cores << " cores)" << std::endl;
        std::cout << "  Status    : " << stringOf(at(*gedf, {"status"}))
                  << std::endl;
        std::cout << "  Reason    : " << stringOf(at(*gedf, {"reason"}))
                  << std::endl;
        std::cout << "  Utilization: "
                  << std::fixed << std::setprecision(3)
                  << doubleOf(at(*gedf, {"utilization"}))
                  << std::defaultfloat << std::endl;
    }

    const ahs::api::JsonValue* recommendation =
        at(*adaptive, {"adaptive", "recommendation"});
    std::cout << std::endl;
    if (recommendation != nullptr &&
        !stringOf(at(*recommendation, {"scheduler"})).empty()) {
        std::cout << "RECOMMENDED" << std::endl;
        line();
        std::cout << "Scheduler : "
                  << stringOf(at(*recommendation, {"scheduler"})) << std::endl;
        std::cout << "Reason    : "
                  << stringOf(at(*recommendation, {"reason"})) << std::endl;
        std::cout << "Basis     : utilization, deadline pressure, "
                     "multicore configuration (engine adaptive analysis)"
                  << std::endl;
        std::cout << "(recommendation only - the engine does not claim "
                     "automatic selection)" << std::endl;
    } else {
        std::cout << "RECOMMENDED" << std::endl;
        line();
        std::cout << "Scheduler : none" << std::endl;
        std::cout << "Reason    : "
                  << stringOf(at(*adaptive, {"execution", "reason"}),
                              "the engine produced no recommendation")
                  << std::endl;
    }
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
    const auto cores = args.flagInt("cores");
    if (cores.has_value() && *cores >= 1 && *cores <= 64) {
        request.cores = *cores;
    }
    const auto quantum = args.flagInt("quantum");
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

    // If the chosen scheduler requires positive periods for real-time
    // schedulability analysis, enforce that all tasks have period > 0.
    if (schedulerRequiresPositivePeriods(request.scheduler)) {
        bool bad = false;
        for (const TaskSpec& t : request.tasks) {
            if (t.period <= 0) {
                bad = true;
                break;
            }
        }
        if (bad) {
            std::cout << "EXPERIMENT REJECTED" << std::endl;
            std::cout << "Reason : Real-time schedulability analysis requires period > 0 for all tasks." << std::endl;
            std::cout << "Hint   : use 'ahsctl task list' and 'ahsctl task create --period N' to fix tasks." << std::endl;
            return 3;
        }
    }

    // A new execution attempt supersedes any previous result, even when the
    // API is unreachable or rejects the request.  This prevents report/status
    // from accidentally showing an older experiment as the current run.
    invalidateResult(config);

    const ahs::api::JsonValue payload = requestToJson(request);
    const HttpResult http = client.postExperiment(payload.serialize() + "\n");
    ahs::api::JsonValue parsed;
    const ApiFailure failure = extractApiError(http, parsed);
    if (failure) {
        printApiError(failure);
        return failure.code == "validation_failed" ? 3 : 2;
    }

    saveRequest(config, request);
    saveResult(config, http.body);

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
// compare (real engine runs, deterministic weighted scoring)
// ---------------------------------------------------------------------------

int commandCompare(const Config& config, HttpClient& client,
                   const Args& args) {
    const auto schedulersSpec = args.flag("schedulers");
    if (!schedulersSpec.has_value()) {
        std::cout << "compare requires --schedulers a,b,c" << std::endl;
        return 1;
    }
    std::vector<std::string> schedulers;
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
    if (schedulers.size() < 2) {
        std::cout << "compare requires at least two schedulers" << std::endl;
        return 1;
    }

    StagedRequest request;
    loadRequest(config, request);
    const long long cores =
        args.flagInt("cores").value_or(request.cores > 0 ? request.cores : 2);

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
            client.postExperiment(payload.serialize() + "\n");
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
    if (schedulersSpec.has_value()) {
        std::vector<std::string> schedulers;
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

        StagedRequest request;
        loadRequest(config, request);
        const long long cores = args.flagInt("cores").value_or(
            request.cores > 0 ? request.cores : 2);

        auto runner = [&](const std::string& scheduler, long long runCores) {
            StagedRequest run = request;
            run.scheduler = ctl::apiSchedulerId(scheduler);
            run.cores = runCores;
            const ahs::api::JsonValue payload = requestToJson(run);
            const HttpResult http =
                client.postExperiment(payload.serialize() + "\n");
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
    ahs::reproducibility::ExperimentStore store("experiments");
    // Also try API if available, but local store is authoritative for offline use
    auto ids = store.listIds();
    // If API is reachable, also list via API and merge
    HttpClient client(config);
    HttpResult health = client.getHealth();
    if (health.error.empty() && health.status == 200) {
        // Try API list
        HttpResult apiList = client.getHealth(); // dummy to keep client warm
        // Use direct HTTP for /experiments/list
        // We reuse HttpClient's internal method? For now, just list local
        // The API list would be via GET /experiments/list, but we don't have a direct method; fallback to local
    }
    std::cout << "EXPERIMENTS (" << ids.size() << ")" << std::endl;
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
    ahs::reproducibility::ExperimentStore store("experiments");
    if (!store.exists(id)) {
        std::cout << "Experiment '" << id << "' not found." << std::endl;
        return 1;
    }
    if (store.isCorrupted(id)) {
        std::cout << "Experiment '" << id << "' is corrupted." << std::endl;
        return 1;
    }
    std::string details;
    if (store.isStale(id, details)) {
        std::cout << "Experiment '" << id << "' is stale: " << details << std::endl;
        return 1;
    }
    auto manifestOpt = store.loadManifest(id);
    if (!manifestOpt.has_value()) {
        std::cout << "Failed to load manifest for '" << id << "'." << std::endl;
        return 1;
    }
    auto& m = *manifestOpt;
    std::cout << "EXPERIMENT " << m.identity.experimentId << std::endl;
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
    auto reqJson = store.loadRequestJson(id);
    if (reqJson.has_value()) {
        std::cout << "  Request canonical: " << m.canonicalRequest.substr(0, 80) << (m.canonicalRequest.size()>80?"...":"") << std::endl;
    }
    return 0;
}

int commandExperimentValidate(const Config& config, const std::string& id) {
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
        std::cout << "VALIDATION PASS for " << id << std::endl;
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
    ahs::reproducibility::ExperimentStore store("experiments");
    if (!store.exists(id)) {
        std::cout << "Experiment '" << id << "' not found." << std::endl;
        return 1;
    }
    std::cout << "Replaying experiment '" << id << "' via real engine..." << std::endl;
    auto res = ahs::reproducibility::ReplayService::replay(id, store);
    std::cout << "Replay success   : " << (res.success ? "YES" : "NO") << std::endl;
    if (!res.error.empty()) std::cout << "Error            : " << res.error << std::endl;
    std::cout << "Identical        : " << (res.identical ? "YES" : "NO") << std::endl;
    if (!res.diff.empty()) std::cout << "Diff             : " << res.diff << std::endl;
    std::cout << "Validated        : " << (res.validation.valid ? "YES" : "NO") << std::endl;
    for (auto& e : res.validation.errors) std::cout << "  - " << e << std::endl;
    std::cout << "Original hash    : " << res.replayedManifest.resultHash << std::endl;
    return (res.success && res.identical) ? 0 : 1;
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
    if (command == "task" && sub == "list") {
        return commandTaskList(config);
    }
    if (command == "task" && sub == "clear") {
        return commandTaskClear(config);
    }
    if (command == "workload" && sub == "classify") {
        HttpClient client(config);
        return commandWorkloadClassify(config, client);
    }
    if (command == "scheduler" && sub == "analyze") {
        HttpClient client(config);
        return commandSchedulerAnalyze(config, client);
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
    if (command == "experiment" && sub == "show") {
        if (args.values.size() < 2) {
            std::cout << "experiment show requires <id>" << std::endl;
            return 1;
        }
        return commandExperimentShow(config, args.values[1]);
    }
    if (command == "experiment" && sub == "validate") {
        if (args.values.size() < 2) {
            std::cout << "experiment validate requires <id>" << std::endl;
            return 1;
        }
        return commandExperimentValidate(config, args.values[1]);
    }
    if (command == "experiment" && sub == "replay") {
        if (args.values.size() < 2) {
            std::cout << "experiment replay requires <id>" << std::endl;
            return 1;
        }
        return commandExperimentReplay(config, args.values[1]);
    }
    if (command == "benchmark") {
        std::vector<std::string> bargs;
        bargs.assign(args.values.begin(), args.values.end());
        // also forward flags as --key value tokens? handleBenchmark parses its own flags from bargs vector
        // We need to reconstruct flags into token stream for benchmark parsing
        // Re-inject flags as --key value
        for (auto& kv : args.flags) {
            bargs.push_back("--" + kv.first);
            if (kv.second != "true") bargs.push_back(kv.second);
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
        std::cout << "a flag requires a value (--name value or --name=value)"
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