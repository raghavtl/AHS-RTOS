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

#include "src/api/ApiJson.h"

namespace {

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------

const char* kDefaultApiUrl = "http://127.0.0.1:8080";
const char* kStateEnv = "AHS_CTL_STATE_DIR";

struct Config {
    std::string host = "127.0.0.1";
    std::uint16_t port = 8080;
    std::string stateDir;
};

std::string homeDir() {
    const char* userProfile = std::getenv("USERPROFILE");
    if (userProfile != nullptr && *userProfile != '\0') {
        return userProfile;
    }
    return ".";
}

std::string defaultStateDir() {
    const char* env = std::getenv(kStateEnv);
    if (env != nullptr && *env != '\0') {
        return env;
    }
    std::string dir = homeDir();
    if (!dir.empty() && dir.back() != '\\' && dir.back() != '/') {
        dir += "\\";
    }
    return dir + ".ahsrtos";
}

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
// Operator state (session staging + recorded results)
// ---------------------------------------------------------------------------

std::string pathOf(const Config& config, const std::string& name) {
    std::string dir = config.stateDir;
    if (dir.empty()) {
        dir = defaultStateDir();
    }
    if (dir.back() != '\\' && dir.back() != '/') {
        dir += "\\";
    }
    return dir + name;
}

std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return "";
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

bool writeFile(const std::string& path, const std::string& content) {
    const std::size_t slash = path.find_last_of("\\/");
    if (slash != std::string::npos) {
        const std::string dir = path.substr(0, slash);
        if (CreateDirectoryA(dir.c_str(), nullptr) == 0 &&
            GetLastError() != ERROR_ALREADY_EXISTS) {
            return false;
        }
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << content;
    out.flush();
    return static_cast<bool>(out);
}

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

// ---------------------------------------------------------------------------
// Helpers over the authoritative Phase 18 document
// ---------------------------------------------------------------------------

const ahs::api::JsonValue* at(const ahs::api::JsonValue& root,
                              const std::vector<std::string>& path) {
    const ahs::api::JsonValue* current = &root;
    for (const std::string& key : path) {
        current = current->find(key);
        if (current == nullptr) {
            return nullptr;
        }
    }
    return current;
}

long long intOf(const ahs::api::JsonValue* value, long long fallback = 0) {
    if (value == nullptr) {
        return fallback;
    }
    const auto integer = value->asInteger();
    if (integer.has_value()) {
        return *integer;
    }
    const auto number = value->asNumber();
    return number.has_value() ? static_cast<long long>(*number) : fallback;
}

// Double access including integer values (utilization fractions etc.).
double doubleOf(const ahs::api::JsonValue* value, double fallback = 0.0) {
    if (value == nullptr) {
        return fallback;
    }
    const auto number = value->asNumber();
    return number.has_value() ? *number : fallback;
}

bool boolOf(const ahs::api::JsonValue* value) {
    if (value == nullptr) {
        return false;
    }
    const auto boolean = value->asBoolean();
    return boolean.has_value() && *boolean;
}

std::string stringOf(const ahs::api::JsonValue* value,
                     const std::string& fallback = "") {
    if (value == nullptr) {
        return fallback;
    }
    const std::string* text = value->asString();
    return text != nullptr ? *text : fallback;
}

std::string taskLabel(long long id) { return "T" + std::to_string(id); }

std::string pct(double value) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(0) << (value * 100.0) << "%";
    return out.str();
}

std::string eventTypeName(const std::string& type) {
    // Engine trace names (see JsonResultWriter eventCountName).
    static const std::map<std::string, std::string> names = {
        {"ARRIVED", "ARRIVED"},         {"CPU", "CPU_STARTED"},
        {"CPU_COMPLETED", "CPU_COMPLETED"}, {"IO", "IO_STARTED"},
        {"IO_COMPLETED", "IO_COMPLETED"}, {"COMPLETED", "COMPLETED"},
        {"CPU_IDLE", "CPU_IDLE"},       {"PREEMPTED", "PREEMPTED"},
        {"MIGRATED", "MIGRATED"},       {"STOLEN", "STOLEN"},
    };
    const auto found = names.find(type);
    return found == names.end() ? type : found->second;
}

// ---------------------------------------------------------------------------
// Console helpers
// ---------------------------------------------------------------------------

void line() {
    std::cout << "--------------------------------" << std::endl;
}

std::string joined(const std::vector<std::string>& parts,
                   const std::string& separator) {
    std::string result;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            result += separator;
        }
        result += parts[i];
    }
    return result;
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

bool parseArgs(const std::vector<std::string>& tokens, Args& args) {
    args = Args{};
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const std::string& token = tokens[i];
        if (token.size() >= 2 && token.compare(0, 2, "--") == 0) {
            const std::string body = token.substr(2);
            const std::size_t equals = body.find('=');
            if (equals != std::string::npos) {
                args.flags[body.substr(0, equals)] = body.substr(equals + 1);
            } else if (body == "json" || body == "help") {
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
        << "AHS-RTOS control terminal (ahsctl, Phase 22)\n"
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
        << "  scheduler analyze            EDF / RM / G-EDF + recommendation\n"
        << "  scheduler list               print the supported scheduler ids\n"
        << "  experiment run <options>     run the staged request (POST)\n"
        << "      [--scheduler S] [--cores N] [--name N] [--quantum Q]\n"
        << "      [--json]                 print the raw Phase 18 document\n"
        << "  experiment status            summary of the last recorded run\n"
        << "  queue status                 queue statistics of the last run\n"
        << "  cores status                 per-core diagnostics (last run)\n"
        << "  trace [--tail N]             recorded engine events (operator form)\n"
        << "  trace task <task-id>         events of one task\n"
        << "  replay [--step T]            deterministic replay of the recorded trace\n"
        << "  compare --schedulers a,b,c   same workload across schedulers\n"
        << "      [--cores N]\n"
        << "\n"
        << "Supported schedulers: lowestid fcfs sjf priority rr rr4 edf rm\n"
        << "  adaptive hybrid phase13 phase14 phase15 phase16 phase17\n"
        << "\n"
        << "The terminal is an OPERATOR view of the same authoritative\n"
        << "execution the dashboard visualizes: experiment and task ids\n"
        << "come from the REST API response and match the dashboard.\n";
    return 0;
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
    std::cout << "lowestid   fcfs       sjf        priority   rr\n"
              << "rr4        edf        rm         adaptive   hybrid\n"
              << "phase13    phase14    phase15    phase16    phase17\n"
              << std::endl;
    std::cout << "phase16/phase17 are the global G-EDF schedulers; the"
              << std::endl;
    std::cout << "dashboard default and the CLI default is phase17."
              << std::endl;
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
    saveRequest(config, request);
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

int commandSchedulerAnalyze(const Config& config, HttpClient& client) {
    StagedRequest request;
    loadRequest(config, request);
    const long long cores =
        request.cores > 0 ? request.cores : 2;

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
                      << intOf(at(*candidate, {"utilization"})) << std::endl;
        }
    }
    const ahs::api::JsonValue* gedf =
        at(*phase17, {"analysis", "gedf"});
    if (gedf != nullptr) {
        std::cout << "gedf (G-EDF, " << cores << " cores)" << std::endl;
        std::cout << "  Status    : " << stringOf(at(*gedf, {"status"}))
                  << std::endl;
        std::cout << "  Reason    : " << stringOf(at(*gedf, {"reason"}))
                  << std::endl;
        std::cout << "  Utilization: " << intOf(at(*gedf, {"utilization"}))
                  << std::endl;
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
        request.scheduler = *scheduler;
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
// compare
// ---------------------------------------------------------------------------

struct ComparisonRow {
    std::string scheduler;
    std::string resolved;
    bool error = false;
    bool skipped = false;
    std::string message;
    double score = 0.0;
    long long deadlineMisses = 0;
    long long totalTime = 0;
    long long migrations = 0;
    long long steals = 0;
    long long contextSwitches = 0;
    double capacityUtilization = 0.0;
    long long completed = 0;
    bool evaluable = false;
};

double metricMax(const std::vector<ComparisonRow>& rows, long long key) {
    double maximum = 0;
    for (const ComparisonRow& row : rows) {
        const double value =
            key == 0
                ? static_cast<double>(row.deadlineMisses)
                : key == 1
                      ? static_cast<double>(row.totalTime)
                      : key == 2
                            ? static_cast<double>(row.migrations)
                            : key == 3
                                  ? static_cast<double>(row.steals)
                                  : static_cast<double>(row.contextSwitches);
        if (value > maximum) {
            maximum = value;
        }
    }
    return maximum > 0 ? maximum : 1.0;
}

double utilizationMax(const std::vector<ComparisonRow>& rows) {
    double maximum = 0;
    for (const ComparisonRow& row : rows) {
        if (row.capacityUtilization > maximum) {
            maximum = row.capacityUtilization;
        }
    }
    return maximum > 0 ? maximum : 1.0;
}

double scoreRow(const ComparisonRow& row,
                const std::vector<ComparisonRow>& rows) {
    // Identical weighted scoring to the Phase 21 dashboard comparison lab
    // (deadlineMisses 40, totalTime 25, migrations 10, steals 10,
    // contextSwitches 5, capacityUtilization 10). Lower is better.
    const double missesMax = metricMax(rows, 0);
    const double timeMax = metricMax(rows, 1);
    const double migrationsMax = metricMax(rows, 2);
    const double stealsMax = metricMax(rows, 3);
    const double switchesMax = metricMax(rows, 4);
    const double utilizationMaxValue = utilizationMax(rows);
    return 40.0 * row.deadlineMisses / missesMax +
           25.0 * row.totalTime / timeMax +
           10.0 * row.migrations / migrationsMax +
           10.0 * row.steals / stealsMax +
           5.0 * row.contextSwitches / switchesMax +
           10.0 * (1.0 - row.capacityUtilization / utilizationMaxValue);
}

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

    std::vector<ComparisonRow> rows;
    for (const std::string& scheduler : schedulers) {
        StagedRequest run = request;
        run.scheduler = scheduler;
        run.cores = cores;
        const ahs::api::JsonValue payload = requestToJson(run);
        const HttpResult http =
            client.postExperiment(payload.serialize() + "\n");
        ahs::api::JsonValue parsed;
        const ApiFailure failure = extractApiError(http, parsed);
        ComparisonRow row;
        row.scheduler = scheduler;
        if (failure) {
            row.error = true;
            row.message = failure.code.empty() ? failure.error
                                               : failure.code + " " +
                                                     failure.field;
            std::cout << "  " << scheduler << " -> ERROR ("
                      << row.message << ")" << std::endl;
            rows.push_back(row);
            continue;
        }
        row.resolved = stringOf(at(parsed, {"scheduler"}));
        const ahs::api::JsonValue* execution = at(parsed, {"execution"});
        if (execution != nullptr && boolOf(at(*execution, {"skipped"}))) {
            row.skipped = true;
            row.message = stringOf(at(*execution, {"reason"}));
            std::cout << "  " << scheduler << " -> SKIPPED ("
                      << row.message << ")" << std::endl;
            rows.push_back(row);
            continue;
        }
        row.evaluable = true;
        row.deadlineMisses = execution != nullptr
                                 ? intOf(at(*execution, {"deadlines", "missed"}))
                                 : 0;
        row.totalTime =
            execution != nullptr ? intOf(at(*execution, {"total_time"})) : 0;
        row.capacityUtilization =
            execution != nullptr
                ? doubleOf(at(*execution, {"capacity_utilization"}))
                : 0.0;
        row.completed =
            execution != nullptr && at(*execution, {"completions"}) != nullptr
                ? static_cast<long long>(at(*execution, {"completions"})->size())
                : 0;
        row.migrations =
            execution != nullptr
                ? intOf(at(*execution, {"totals", "migrations"}))
                : 0;
        row.steals =
            execution != nullptr ? intOf(at(*execution, {"totals", "steals"}))
                                 : 0;
        row.contextSwitches =
            execution != nullptr
                ? intOf(at(*execution, {"totals", "context_switches"}))
                : 0;
        std::cout << "  " << scheduler << " -> done (t=" << row.totalTime
                  << ", misses=" << row.deadlineMisses << ")" << std::endl;
        rows.push_back(row);
    }

    std::cout << std::endl;
    std::cout << "RESULTS (authoritative API runs of the same workload)"
              << std::endl;
    line();
    std::cout << "scheduler       time   util     miss  migr  steal  "
                 "switch  done"
              << std::endl;
    for (const ComparisonRow& row : rows) {
        if (!row.evaluable) {
            std::cout << std::setw(15) << std::left << row.scheduler
                      << (row.error ? "ERROR" : "SKIPPED") << std::endl;
            continue;
        }
        std::ostringstream util;
        util << std::fixed << std::setprecision(0)
             << (row.capacityUtilization * 100.0) << "%";
        std::cout << std::setw(15) << std::left << row.scheduler
                  << std::setw(8) << std::right << row.totalTime
                  << " " << std::setw(7) << std::right << util.str()
                  << " " << std::setw(6) << std::right << row.deadlineMisses
                  << " " << std::setw(6) << std::right << row.migrations
                  << " " << std::setw(7) << std::right << row.steals
                  << " " << std::setw(8) << std::right
                  << row.contextSwitches
                  << " " << std::setw(6) << std::right << row.completed
                  << std::endl;
    }

    std::vector<ComparisonRow> evaluated;
    for (const ComparisonRow& row : rows) {
        if (row.evaluable) {
            evaluated.push_back(row);
        }
    }
    if (evaluated.size() < 2) {
        std::cout << std::endl;
        std::cout << "BEST FOR THIS WORKLOAD : (not determinable - fewer "
                     "than two evaluable runs)"
                  << std::endl;
        return 0;
    }

    std::size_t bestIndex = 0;
    double bestScore = 0;
    for (std::size_t i = 0; i < evaluated.size(); ++i) {
        const double score = scoreRow(evaluated[i], evaluated);
        // Keep the weight table in the same order as the dashboard so both
        // views agree on the winner.
        evaluated[i].score = score;
        if (i == 0 || score < bestScore) {
            bestScore = score;
            bestIndex = i;
        }
    }
    const double runnerScore =
        bestIndex == 0 ? evaluated[1].score : evaluated[0].score;
    const ComparisonRow& best = evaluated[bestIndex];
    const bool tie = runnerScore - bestScore <=
                     std::max(0.02 * bestScore, 0.0001);

    std::cout << std::endl;
    std::cout << "BEST FOR THIS WORKLOAD" << std::endl;
    line();
    if (tie) {
        std::cout << "Tie between " << best.scheduler << " and "
                  << (bestIndex == 0 ? evaluated[1].scheduler
                                     : evaluated[0].scheduler)
                  << " (weighted scores within the 2% tolerance)."
                  << std::endl;
    } else {
        std::cout << "Scheduler : " << best.scheduler << std::endl;
        std::cout << "Score     : " << std::fixed << std::setprecision(3)
                  << bestScore << " (lower is better)" << std::endl;
        std::cout << "Why       : deterministic weighted comparison of the "
                     "authoritative"
                  << std::endl;
        std::cout << "             results (deadline misses 40, total time "
                     "25, migrations"
                  << std::endl;
        std::cout << "             10, work stealing 10, context switches 5, "
                     "capacity"
                  << std::endl;
        std::cout << "             utilization 10) - identical scoring to "
                     "the dashboard."
                  << std::endl;
        std::cout << "This is the best scheduler FOR THIS WORKLOAD AND "
                     "CONFIGURATION,"
                  << std::endl;
        std::cout << "not a claim of universal superiority." << std::endl;
    }
    return 0;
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