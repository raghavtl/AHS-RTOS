#include "src/api/SocketPlatform.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>

#include "src/api/ApiController.h"
#include "src/api/ApiJson.h"
#include "src/api/HttpServer.h"
#include "src/application/ExperimentService.h"

namespace ahs {
namespace api {
namespace {

// ---------------------------------------------------------------------------
// Minimal raw HTTP client for tests (real TCP against the in-process server)
// ---------------------------------------------------------------------------

struct HttpRawResponse {
    int status = 0;
    std::string reason;
    std::map<std::string, std::string> headers;  // lower-case names
    std::string body;
};

std::string trim(const std::string& value) {
    std::size_t begin = 0;
    while (begin < value.size() &&
           (value[begin] == ' ' || value[begin] == '\t')) {
        ++begin;
    }
    std::size_t end = value.size();
    while (end > begin && (value[end - 1] == ' ' || value[end - 1] == '\t')) {
        --end;
    }
    return value.substr(begin, end - begin);
}

std::string lower(std::string value) {
    for (char& c : value) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return value;
}

void parseRawResponse(const std::string& raw, HttpRawResponse& out) {
    const std::size_t split = raw.find("\r\n\r\n");
    if (split == std::string::npos) {
        ADD_FAILURE() << "response has no header/body separator";
        return;
    }
    const std::string head = raw.substr(0, split);
    out.body = raw.substr(split + 4);
    const std::size_t lineEnd = head.find("\r\n");
    if (lineEnd == std::string::npos) {
        ADD_FAILURE() << "response has no status line";
        return;
    }
    const std::string statusLine = head.substr(0, lineEnd);
    const std::size_t first = statusLine.find(' ');
    const std::size_t second = statusLine.find(' ', first + 1);
    if (first == std::string::npos || second == std::string::npos) {
        ADD_FAILURE() << "malformed status line: " << statusLine;
        return;
    }
    out.status = std::stoi(statusLine.substr(first + 1, second - first - 1));
    out.reason = statusLine.substr(second + 1);
    std::size_t position = lineEnd + 2;
    while (position < head.size()) {
        const std::size_t next = head.find("\r\n", position);
        const std::string line =
            head.substr(position, (next == std::string::npos
                                       ? head.size()
                                       : next) -
                                      position);
        position = next == std::string::npos ? head.size() : next + 2;
        if (line.empty()) {
            continue;
        }
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        const std::string name = lower(trim(line.substr(0, colon)));
        out.headers[name] = trim(line.substr(colon + 1));
    }
}

HttpRawResponse sendRaw(std::uint16_t port, const std::string& raw) {
    HttpRawResponse response;
    const ahs::net::Socket sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == ahs::net::invalidSocket) {
        ADD_FAILURE() << "client socket failed: " << ahs::net::lastError();
        return response;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    if (connect(sock, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)) == ahs::net::socketError) {
        ADD_FAILURE() << "connect failed: " << ahs::net::lastError();
        ahs::net::closeSocket(sock);
        return response;
    }
    const int timeoutMs = 5000;
    ahs::net::setTimeout(sock, SO_RCVTIMEO, timeoutMs);

    std::size_t sent = 0;
    while (sent < raw.size()) {
        const int rc = ahs::net::sendBytes(sock, raw.data() + sent,
                            static_cast<int>(raw.size() - sent), 0);
        if (rc == ahs::net::socketError) {
            ADD_FAILURE() << "send failed: " << ahs::net::lastError();
            ahs::net::closeSocket(sock);
            return response;
        }
        sent += static_cast<std::size_t>(rc);
    }

    std::string buffer;
    char chunk[8192];
    while (true) {
        const int rc = ahs::net::receiveBytes(sock, chunk, sizeof(chunk), 0);
        if (rc == 0) {
            break;
        }
        if (rc == ahs::net::socketError) {
            ADD_FAILURE() << "recv failed: " << ahs::net::lastError();
            break;
        }
        buffer.append(chunk, static_cast<std::size_t>(rc));
    }
    ahs::net::closeSocket(sock);
    parseRawResponse(buffer, response);
    return response;
}

HttpRawResponse get(std::uint16_t port, const std::string& target) {
    const std::string raw = "GET " + target +
                            " HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                            "Connection: close\r\n\r\n";
    return sendRaw(port, raw);
}

HttpRawResponse post(std::uint16_t port, const std::string& body,
                     bool withContentType = true,
                     const std::string& contentType = "application/json",
                     const std::string& extraHeaders = "") {
    std::string raw = "POST /experiments HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                      "Connection: close\r\n";
    if (withContentType) {
        raw += "Content-Type: " + contentType + "\r\n";
    }
    if (!extraHeaders.empty()) {
        raw += extraHeaders + "\r\n";
    }
    raw += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" +
           body;
    return sendRaw(port, raw);
}

// ---------------------------------------------------------------------------
// JSON access helpers for assertions
// ---------------------------------------------------------------------------

JsonValue parseBody(const std::string& body) {
    JsonValue value;
    JsonParseError error;
    EXPECT_TRUE(parseJson(body, value, error))
        << "response body must be JSON: " << error.message
        << " body: " << body;
    return value;
}

// Walks a chain of object keys; returns nullptr on any miss.
const JsonValue* at(const JsonValue& root,
                    std::initializer_list<const char*> path) {
    const JsonValue* current = &root;
    for (const char* key : path) {
        if (current == nullptr || !current->isObject()) {
            return nullptr;
        }
        current = current->find(key);
    }
    return current;
}

std::optional<std::int64_t> intAt(const JsonValue& root,
                                  std::initializer_list<const char*> path) {
    const JsonValue* value = at(root, path);
    if (value == nullptr) {
        return std::nullopt;
    }
    return value->asInteger();
}

std::optional<std::string> stringAt(const JsonValue& root,
                                    std::initializer_list<const char*> path) {
    const JsonValue* value = at(root, path);
    if (value == nullptr) {
        return std::nullopt;
    }
    const std::string* text = value->asString();
    if (text == nullptr) {
        return std::nullopt;
    }
    return *text;
}

std::optional<double> numberAt(const JsonValue& root,
                               std::initializer_list<const char*> path) {
    const JsonValue* value = at(root, path);
    if (value == nullptr) {
        return std::nullopt;
    }
    return value->asNumber();
}

// ---------------------------------------------------------------------------
// Reference workload (Phase 20 specification section 23)
// ---------------------------------------------------------------------------

std::string referenceRequest() {
    return std::string(
        "{"
        "\"scheduler\":\"phase17\","
        "\"cores\":2,"
        "\"workload\":{\"tasks\":["
        "{\"id\":1,\"arrival\":0,\"priority\":2,\"deadline\":20,"
        "\"period\":20,\"wcet\":11,"
        "\"phases\":[{\"type\":\"CPU\",\"duration\":8},"
        "{\"type\":\"IO\",\"duration\":4},"
        "{\"type\":\"CPU\",\"duration\":3}]},"
        "{\"id\":2,\"arrival\":5,\"priority\":1,\"deadline\":15,"
        "\"period\":15,\"wcet\":5,"
        "\"phases\":[{\"type\":\"CPU\",\"duration\":5}]},"
        "{\"id\":3,\"arrival\":2,\"priority\":3,\"deadline\":25,"
        "\"period\":25,\"wcet\":20,"
        "\"phases\":[{\"type\":\"CPU\",\"duration\":4},"
        "{\"type\":\"IO\",\"duration\":6},"
        "{\"type\":\"CPU\",\"duration\":5},"
        "{\"type\":\"IO\",\"duration\":2},"
        "{\"type\":\"CPU\",\"duration\":3}]}"
        "]}}");
}

// ---------------------------------------------------------------------------
// Fixture: in-process server on an ephemeral loopback port
// ---------------------------------------------------------------------------

class ApiHttpTest : public ::testing::Test {
protected:
    static HttpServer::Settings ephemeralSettings() {
        HttpServer::Settings settings;
        settings.port = 0;
        return settings;
    }

    void SetUp() override {
        std::string error;
        ASSERT_TRUE(server_.start(
            [this](const HttpRequest& request) {
                return controller_.handle(request);
            },
            error))
            << error;
        port_ = server_.boundPort();
        ASSERT_NE(0, port_);
    }

    void TearDown() override { server_.stop(); }

    std::uint16_t port_ = 0;
    ahs::app::ExperimentService service_;
    RequestMapper mapper_;
    ApiController controller_{service_, mapper_};
    HttpServer server_{ephemeralSettings()};
};

// ---------------------------------------------------------------------------
// Health
// ---------------------------------------------------------------------------

TEST_F(ApiHttpTest, HealthOk) {
    const HttpRawResponse response = get(port_, "/health");
    EXPECT_EQ(200, response.status);
    EXPECT_EQ("OK", response.reason);
    EXPECT_EQ("application/json; charset=utf-8",
              response.headers.at("content-type"));
    EXPECT_EQ("close", response.headers.at("connection"));
    EXPECT_EQ(std::to_string(response.body.size()),
              response.headers.at("content-length"));
    EXPECT_EQ("{\"status\":\"ok\"}\n", response.body);
}

TEST_F(ApiHttpTest, HealthIgnoresQueryString) {
    const HttpRawResponse response = get(port_, "/health?verbose=1");
    EXPECT_EQ(200, response.status);
    EXPECT_EQ("{\"status\":\"ok\"}\n", response.body);
}

TEST_F(ApiHttpTest, IncompleteConnectionDoesNotBlockHealth) {
    const auto stalled = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    ASSERT_NE(stalled, ahs::net::invalidSocket);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port_);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    const auto connected = connect(stalled, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    if (connected == 0) {
        const std::string partial = "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\n";
        EXPECT_GT(ahs::net::sendBytes(stalled, partial.data(), static_cast<int>(partial.size()), 0), 0);
        EXPECT_EQ(200, get(port_, "/health").status);
    }
    ahs::net::closeSocket(stalled);
    ASSERT_EQ(0, connected);
}

TEST_F(ApiHttpTest, SchedulersEndpointServesThePublicCatalog) {
    const HttpRawResponse response = get(port_, "/schedulers");
    ASSERT_EQ(200, response.status) << response.body;
    EXPECT_EQ("application/json; charset=utf-8",
              response.headers.at("content-type"));
    const JsonValue document = parseBody(response.body);
    const JsonValue* schedulers = at(document, {"schedulers"});
    ASSERT_NE(nullptr, schedulers);
    ASSERT_TRUE(schedulers->isArray());
    // The catalog is the operator-facing set - never phaseNN aliases.
    std::vector<std::string> ids;
    EXPECT_EQ(8, schedulers->size());
    for (const JsonValue& entry : *schedulers->asArray()) {
        const std::string* id = entry.find("id")->asString();
        ASSERT_NE(nullptr, id);
        ASSERT_NE(nullptr, entry.find("name")->asString());
        EXPECT_FALSE(id->substr(0, 5) == "phase")
            << "the public catalog must not expose phaseNN ids: " << *id;
        ids.push_back(*id);
    }
    EXPECT_EQ("fcfs", ids[0]);
    EXPECT_EQ("gedf", ids.back());
    for (const char* absent : {"lowestid", "adaptive", "hybrid"}) {
        EXPECT_EQ(std::find(ids.begin(), ids.end(), absent), ids.end())
            << "the public catalog must not advertise " << absent;
    }
    // POSTing the public G-EDF id must resolve to the engine's global EDF.
    const std::string body =
        "{\"scheduler\":\"gedf\",\"cores\":1,\"workload\":{\"tasks\":["
        "{\"id\":1,\"arrival\":0,\"priority\":1,\"deadline\":10,"
        "\"period\":10,\"wcet\":3,"
        "\"phases\":[{\"type\":\"CPU\",\"duration\":3}]}]}}";
    const HttpRawResponse runResponse = post(port_, body);
    ASSERT_EQ(200, runResponse.status) << runResponse.body;
    const JsonValue runDocument = parseBody(runResponse.body);
    EXPECT_EQ("G-EDF", stringAt(runDocument, {"scheduler"}));
    EXPECT_EQ("phase17", stringAt(runDocument, {"mode"}));
}

TEST_F(ApiHttpTest, UnknownPathsAreNotFound) {
    EXPECT_EQ(404, get(port_, "/nope").status);
    EXPECT_EQ(404, get(port_, "/health/").status);
    EXPECT_EQ(404, get(port_, "/experiments/").status);
    EXPECT_EQ(404, get(port_, "/schedulers/").status);
}

// ---------------------------------------------------------------------------
// Reference end-to-end experiment (spec section 23)
// ---------------------------------------------------------------------------

TEST_F(ApiHttpTest, ReferenceExperimentMatchesSpec) {
    const HttpRawResponse response = post(port_, referenceRequest());
    ASSERT_EQ(200, response.status) << response.body;
    EXPECT_EQ("application/json; charset=utf-8",
              response.headers.at("content-type"));
    const JsonValue document = parseBody(response.body);

    EXPECT_EQ(1, intAt(document, {"schema"}));
    EXPECT_EQ("AHS-RTOS", stringAt(document, {"program"}));
    EXPECT_EQ("phase17", stringAt(document, {"mode"}));
    EXPECT_EQ("G-EDF", stringAt(document, {"scheduler"}));
    EXPECT_EQ(2, intAt(document, {"core_count"}));
    EXPECT_EQ("inline", stringAt(document, {"workload_source"}));

    // Workload echo.
    EXPECT_EQ(3, intAt(document, {"workload", "task_count"}));
    EXPECT_EQ(28, intAt(document, {"workload", "cpu_demand"}));
    EXPECT_EQ(12, intAt(document, {"workload", "io_demand"}));
    EXPECT_NEAR(1.36333,
                numberAt(document, {"workload", "utilization"}).value_or(0),
                1e-4);
    const JsonValue* tasks = at(document, {"workload", "tasks"});
    ASSERT_NE(nullptr, tasks);
    ASSERT_TRUE(tasks->isArray());
    ASSERT_EQ(3, tasks->size());
    const JsonValue* firstTask = &(*tasks->asArray())[0];
    EXPECT_EQ(1, firstTask->find("id")->asInteger());
    EXPECT_EQ(11, firstTask->find("wcet")->asInteger());
    EXPECT_EQ(11, firstTask->find("cpu_demand")->asInteger());
    EXPECT_EQ(4, firstTask->find("io_demand")->asInteger());
    const JsonValue* phases = firstTask->find("phases");
    ASSERT_NE(nullptr, phases);
    ASSERT_EQ(3, phases->size());
    EXPECT_EQ("CPU",
              *(*phases->asArray())[0].find("type")->asString());
    EXPECT_EQ(8, (*phases->asArray())[0].find("duration")->asInteger());
    EXPECT_EQ("IO", *(*phases->asArray())[1].find("type")->asString());
    EXPECT_EQ(4, (*phases->asArray())[1].find("duration")->asInteger());
    EXPECT_EQ("CPU", *(*phases->asArray())[2].find("type")->asString());
    EXPECT_EQ(3, (*phases->asArray())[2].find("duration")->asInteger());

    // T3 needs its declared CPU budget of 20 plus 8 I/O ticks against D=25.
    // Its simulated phases use 12 CPU ticks. The two-core bound is 2-0.8=1.2.
    EXPECT_EQ("NOT_SCHEDULABLE",
              stringAt(document, {"analysis", "gedf", "status"}));
    EXPECT_NEAR(1.2,
                numberAt(document, {"analysis", "gedf", "bound"}).value_or(0),
                1e-4);
    EXPECT_NEAR(0.8,
                numberAt(document, {"analysis", "gedf_max_utilization"})
                    .value_or(0),
                1e-4);
    EXPECT_EQ("NOT_SCHEDULABLE",
              stringAt(document, {"analysis", "edf", "status"}));
    EXPECT_EQ("NOT_SCHEDULABLE",
              stringAt(document, {"analysis", "rm", "status"}));

    // T2 preempts T3 at tick 5. Completions are 15 / 10 / 25.
    const JsonValue* skipped = at(document, {"execution", "skipped"});
    ASSERT_NE(nullptr, skipped);
    EXPECT_FALSE(skipped->asBoolean().value_or(true));
    EXPECT_EQ(28, intAt(document, {"execution", "cpu_busy_time"}));
    EXPECT_EQ(15, intAt(document, {"execution", "completions", "1"}));
    EXPECT_EQ(10, intAt(document, {"execution", "completions", "2"}));
    EXPECT_EQ(25, intAt(document, {"execution", "completions", "3"}));
    const JsonValue* allMet =
        at(document, {"execution", "deadlines", "all_met"});
    ASSERT_NE(nullptr, allMet);
    EXPECT_TRUE(allMet->asBoolean().value_or(false));
    EXPECT_EQ(3, intAt(document, {"execution", "deadlines", "met_count"}));
    EXPECT_EQ(0, intAt(document, {"execution", "deadlines", "missed"}));
    const JsonValue* perCore = at(document, {"execution", "per_core"});
    ASSERT_NE(nullptr, perCore);
    ASSERT_EQ(2, perCore->size());
    EXPECT_EQ(20, (*perCore->asArray())[0].find("busy")->asInteger());
    EXPECT_EQ(8, (*perCore->asArray())[1].find("busy")->asInteger());
    EXPECT_EQ("global",
              stringAt(document, {"execution", "queue", "mode"}));
    EXPECT_EQ(1, intAt(document, {"execution", "totals", "migrations"}));
    EXPECT_EQ(0, intAt(document, {"execution", "totals", "steals"}));

    // Phase 17 feasibility verdict.
    EXPECT_EQ("CONSISTENT", stringAt(document, {"feasibility", "verdict"}));

    // Authoritative event stream: the engine must expose per-event
    // timestamps, task ids, core ids and migration targets.
    const JsonValue* events = at(document, {"execution", "events"});
    ASSERT_NE(nullptr, events);
    ASSERT_TRUE(events->isArray());
    const std::size_t eventCount = events->size();
    EXPECT_GE(eventCount, 3u * 3u);
    int arrivals = 0;
    int completions = 0;
    const JsonValue* migratedEvent = nullptr;
    bool sawCoreEvent = false;
    for (std::size_t i = 0; i < eventCount; ++i) {
        const JsonValue* entry = &(*events->asArray())[i];
        ASSERT_NE(nullptr, entry->find("time"));
        ASSERT_NE(nullptr, entry->find("type"));
        const std::string* type = entry->find("type")->asString();
        ASSERT_NE(nullptr, type);
        if (*type == "ARRIVED") {
            ++arrivals;
        } else if (*type == "COMPLETED") {
            ++completions;
        }
        if (*type == "MIGRATED" && migratedEvent == nullptr) {
            migratedEvent = entry;
        }
        if (entry->find("core") != nullptr) {
            sawCoreEvent = true;
        }
    }
    EXPECT_EQ(3, arrivals);
    EXPECT_EQ(3, completions);
    EXPECT_TRUE(sawCoreEvent);
    ASSERT_NE(nullptr, migratedEvent);
    ASSERT_NE(nullptr, migratedEvent->find("task"));
    const std::optional<std::int64_t> migratedTask =
        migratedEvent->find("task")->asInteger();
    ASSERT_TRUE(migratedTask.has_value());
    EXPECT_TRUE(*migratedTask >= 1 && *migratedTask <= 3)
        << "migrated task " << *migratedTask
        << " must reference the reference workload";
    ASSERT_NE(nullptr, migratedEvent->find("core"));
    ASSERT_NE(nullptr, migratedEvent->find("target_core"));
    EXPECT_NE(migratedEvent->find("core")->asInteger(),
              migratedEvent->find("target_core")->asInteger());

    // Engine-reported queue shape must be present and numeric.
    EXPECT_EQ("global",
              stringAt(document, {"execution", "queue", "mode"}));
    EXPECT_TRUE(intAt(document, {"execution", "queue", "max_ready"})
                    .has_value());
    EXPECT_TRUE(intAt(document, {"execution", "queue",
                                 "successful_enqueues"})
                    .has_value());

    // Event counts must cover the same type vocabulary as the stream.
    const JsonValue* eventCounts =
        at(document, {"execution", "event_counts"});
    ASSERT_NE(nullptr, eventCounts);
    ASSERT_TRUE(eventCounts->isObject());
    EXPECT_EQ(3, intAt(document, {"execution", "event_counts",
                                  "ARRIVED"}));
    EXPECT_EQ(3, intAt(document, {"execution", "event_counts",
                                  "COMPLETED"}));
}

TEST_F(ApiHttpTest, FileWorkloadMatchesInline) {
    const HttpRawResponse inlineResponse = post(port_, referenceRequest());
    ASSERT_EQ(200, inlineResponse.status);
    const JsonValue inlineDocument = parseBody(inlineResponse.body);

    const std::string fileRequest =
        "{\"scheduler\":\"phase17\",\"cores\":2,\"workload\":{\"file\":"
        "\"examples/workloads/basic_workload.txt\"}}";
    const HttpRawResponse fileResponse = post(port_, fileRequest);
    ASSERT_EQ(200, fileResponse.status) << fileResponse.body;
    const JsonValue fileDocument = parseBody(fileResponse.body);

    EXPECT_EQ(3, intAt(fileDocument, {"workload", "task_count"}));
    EXPECT_EQ(28, intAt(fileDocument, {"workload", "cpu_demand"}));
    EXPECT_EQ(12, intAt(fileDocument, {"workload", "io_demand"}));
    EXPECT_EQ(15, intAt(fileDocument, {"execution", "completions", "1"}));
    EXPECT_EQ(10, intAt(fileDocument, {"execution", "completions", "2"}));
    EXPECT_EQ(25, intAt(fileDocument, {"execution", "completions", "3"}));
    EXPECT_EQ("CONSISTENT", stringAt(fileDocument, {"feasibility", "verdict"}));
    EXPECT_EQ("examples/workloads/basic_workload.txt",
              stringAt(fileDocument, {"workload_source"}));
    // The two responses differ only in workload_source and the
    // per-run experiment identity; everything else (workload, analysis,
    // execution) must be byte-identical.
    JsonValue inlineNormalized = inlineDocument;
    inlineNormalized.put("workload_source", JsonValue::makeString("same"));
    inlineNormalized.put("experiment_id", JsonValue::makeString("EXP-000"));
    JsonValue fileNormalized = fileDocument;
    fileNormalized.put("workload_source", JsonValue::makeString("same"));
    fileNormalized.put("experiment_id", JsonValue::makeString("EXP-000"));
    EXPECT_EQ(inlineNormalized.serialize(), fileNormalized.serialize());
}

TEST_F(ApiHttpTest, EverySupportedSchedulerServes) {
    const char* schedulers[] = {
        "lowestid", "fcfs", "sjf", "priority", "rr", "rr4", "edf",
        "rm", "adaptive", "hybrid", "gedf", "phase13", "phase14",
        "phase15", "phase16", "phase17",
    };
    for (const char* scheduler : schedulers) {
        const std::string body =
            std::string("{\"scheduler\":\"") + scheduler +
            "\",\"cores\":1,\"workload\":{\"tasks\":["
            "{\"id\":1,\"arrival\":0,\"priority\":2,\"deadline\":20,"
            "\"period\":20,\"wcet\":11,"
            "\"phases\":[{\"type\":\"CPU\",\"duration\":8},"
            "{\"type\":\"IO\",\"duration\":4},"
            "{\"type\":\"CPU\",\"duration\":3}]},"
            "{\"id\":2,\"arrival\":5,\"priority\":1,\"deadline\":15,"
            "\"period\":15,\"wcet\":5,"
            "\"phases\":[{\"type\":\"CPU\",\"duration\":5}]},"
            "{\"id\":3,\"arrival\":2,\"priority\":3,\"deadline\":25,"
            "\"period\":25,\"wcet\":20,"
            "\"phases\":[{\"type\":\"CPU\",\"duration\":4},"
            "{\"type\":\"IO\",\"duration\":6},"
            "{\"type\":\"CPU\",\"duration\":5},"
            "{\"type\":\"IO\",\"duration\":2},"
            "{\"type\":\"CPU\",\"duration\":3}]}]}}";
        const HttpRawResponse response = post(port_, body);
        EXPECT_EQ(200, response.status)
            << "scheduler " << scheduler << ": " << response.body;
        const JsonValue document = parseBody(response.body);
        // mode is the engine identifier; every global-EDF spelling (gedf,
        // the historic phase16 id, and the phase17 engine id) resolves to
        // the engine's single canonical global-EDF id (phase17).
        const bool globalEdf =
            std::string(scheduler) == "gedf" ||
            std::string(scheduler) == "phase16" ||
            std::string(scheduler) == "phase17";
        const std::string expectedMode =
            globalEdf ? "phase17" : scheduler;
        EXPECT_EQ(expectedMode, stringAt(document, {"mode"}));
        EXPECT_EQ(3, intAt(document, {"workload", "task_count"}));
    }
}

TEST_F(ApiHttpTest, EmptyWorkloadIsExplicit) {
    const HttpRawResponse response =
        post(port_, "{\"scheduler\":\"fcfs\",\"workload\":{}}");
    ASSERT_EQ(200, response.status) << response.body;
    const JsonValue document = parseBody(response.body);
    EXPECT_EQ(0, intAt(document, {"workload", "task_count"}));
    EXPECT_EQ(0, intAt(document, {"workload", "cpu_demand"}));
    EXPECT_EQ(0, intAt(document, {"workload", "io_demand"}));
    EXPECT_EQ(0, intAt(document, {"execution", "deadlines", "missed"}));
    const JsonValue* tasks = at(document, {"workload", "tasks"});
    ASSERT_NE(nullptr, tasks);
    EXPECT_EQ(0, tasks->size());
    const HttpRawResponse tasksResponse =
        post(port_, "{\"scheduler\":\"fcfs\",\"workload\":{\"tasks\":[]}}");
    ASSERT_EQ(200, tasksResponse.status) << tasksResponse.body;
    EXPECT_EQ(0, intAt(parseBody(tasksResponse.body),
                       {"workload", "task_count"}));
}

TEST_F(ApiHttpTest, RoundRobinQuantumIsHonored) {
    const std::string body =
        "{\"scheduler\":\"rr\",\"quantum\":7,\"workload\":{\"tasks\":["
        "{\"id\":1,\"arrival\":0,\"priority\":0,\"deadline\":20,"
        "\"period\":20,\"wcet\":11,"
        "\"phases\":[{\"type\":\"CPU\",\"duration\":11}]}]}}";
    const HttpRawResponse response = post(port_, body);
    ASSERT_EQ(200, response.status) << response.body;
    const JsonValue document = parseBody(response.body);
    EXPECT_EQ(7, intAt(document, {"quantum"}));
    EXPECT_EQ("rr", stringAt(document, {"mode"}));
}

TEST_F(ApiHttpTest, CooperativeDispatchUsesEngineQuantumAndRejectsDuplicateTasks) {
    const auto dispatch = [this](const std::string& ready) {
        const std::string body = R"({"request":{"scheduler":"dqrr","cores":2,"workload":{"tasks":[)"
            R"({"id":1,"arrival":0,"priority":0,"deadline":0,"period":0,"phases":[{"type":"CPU","duration":8}]},)"
            R"({"id":2,"arrival":0,"priority":0,"deadline":0,"period":0,"phases":[{"type":"CPU","duration":3}]}]}},)"
            R"("worker":0,"ready":)" + ready + "}";
        return sendRaw(port_, "POST /schedulers/dispatch HTTP/1.1\r\nHost: 127.0.0.1\r\n"
            "Content-Type: application/json\r\nConnection: close\r\nContent-Length: " +
            std::to_string(body.size()) + "\r\n\r\n" + body);
    };
    EXPECT_EQ(405, get(port_, "/schedulers/dispatch").status);
    const auto result = dispatch(
        R"([{"id":1,"remaining":7,"ready_time":0},{"id":2,"remaining":2,"ready_time":0}])");
    ASSERT_EQ(200, result.status) << result.body;
    const auto document = parseBody(result.body);
    EXPECT_EQ(1, intAt(document, {"task"}));
    EXPECT_EQ(2, intAt(document, {"quantum"}));
    const auto duplicate = dispatch(
        R"([{"id":1,"remaining":7,"ready_time":0},{"id":1,"remaining":2,"ready_time":0}])");
    EXPECT_EQ(400, duplicate.status);
    EXPECT_EQ("invalid_dispatch", stringAt(parseBody(duplicate.body), {"error", "code"}));
}

TEST_F(ApiHttpTest, MetadataIsAccepted) {
    const std::string body =
        "{\"scheduler\":\"fcfs\",\"workload\":{},"
        "\"experimentName\":\"smoke\",\"description\":\"desc\","
        "\"metadata\":{\"trace\":\"42\"}}";
    EXPECT_EQ(200, post(port_, body).status);
}

// ---------------------------------------------------------------------------
// Validation errors over HTTP
// ---------------------------------------------------------------------------

TEST_F(ApiHttpTest, SchedulerValidationErrors) {
    HttpRawResponse response =
        post(port_, "{\"workload\":{}}");
    ASSERT_EQ(400, response.status);
    EXPECT_EQ("missing_scheduler",
              stringAt(parseBody(response.body), {"error", "code"}));
    response = post(port_, "{\"scheduler\":\"lol\",\"workload\":{}}");
    ASSERT_EQ(400, response.status);
    EXPECT_EQ("invalid_scheduler",
              stringAt(parseBody(response.body), {"error", "code"}));
    EXPECT_EQ("scheduler",
              stringAt(parseBody(response.body), {"error", "field"}));
}

TEST_F(ApiHttpTest, WorkloadValidationErrors) {
    HttpRawResponse response =
        post(port_, "{\"scheduler\":\"fcfs\"}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("missing_workload",
              stringAt(parseBody(response.body), {"error", "code"}));
    response =
        post(port_, "{\"scheduler\":\"fcfs\",\"workload\":\"file.txt\"}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("invalid_workload",
              stringAt(parseBody(response.body), {"error", "code"}));
    response =
        post(port_, "{\"scheduler\":\"fcfs\",\"workload\":{\"file\":"
                    "\"x.txt\",\"tasks\":[{\"id\":1,\"arrival\":0,"
                    "\"priority\":0,\"deadline\":1,\"period\":1}]}}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("conflicting_workload_sources",
              stringAt(parseBody(response.body), {"error", "code"}));
    response = post(port_, "{\"scheduler\":\"fcfs\",\"workload\":{\"file\":"
                           "\"no_such_file_anywhere.txt\"}}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("workload_file_not_found",
              stringAt(parseBody(response.body), {"error", "code"}));
}

TEST_F(ApiHttpTest, TaskValidationErrors) {
    HttpRawResponse response = post(
        port_,
        "{\"scheduler\":\"fcfs\",\"workload\":{\"tasks\":[{\"id\":1,"
        "\"arrival\":0,\"priority\":0,\"deadline\":1,\"period\":1,"
        "\"phases\":[{\"type\":\"CPU\",\"duration\":1}]},"
        "{\"id\":1,\"arrival\":0,\"priority\":0,\"deadline\":1,"
        "\"period\":1,"
        "\"phases\":[{\"type\":\"CPU\",\"duration\":1}]}]}}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("duplicate_task_id",
              stringAt(parseBody(response.body), {"error", "code"}));
    response = post(
        port_,
        "{\"scheduler\":\"fcfs\",\"workload\":{\"tasks\":[{\"id\":1,"
        "\"arrival\":0,\"priority\":0,\"deadline\":1,\"period\":1}]}}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("invalid_phase",
              stringAt(parseBody(response.body), {"error", "code"}));
    EXPECT_EQ("workload.tasks[0].phases",
              stringAt(parseBody(response.body), {"error", "field"}));
    response = post(
        port_,
        "{\"scheduler\":\"fcfs\",\"workload\":{\"tasks\":[{\"id\":1,"
        "\"arrival\":0,\"priority\":0,\"deadline\":1,\"period\":1,"
        "\"phases\":[{\"type\":\"gpu\",\"duration\":8}]}]}}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("invalid_phase",
              stringAt(parseBody(response.body), {"error", "code"}));
    EXPECT_EQ("workload.tasks[0].phases[0].type",
              stringAt(parseBody(response.body), {"error", "field"}));
    response = post(
        port_,
        "{\"scheduler\":\"fcfs\",\"workload\":{\"tasks\":[{\"id\":1,"
        "\"arrival\":0,\"priority\":0,\"deadline\":1,\"period\":1,"
        "\"wcet\":-1}]}}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("invalid_wcet",
              stringAt(parseBody(response.body), {"error", "code"}));
}

TEST_F(ApiHttpTest, CoresValidationErrors) {
    HttpRawResponse response =
        post(port_, "{\"scheduler\":\"fcfs\",\"workload\":{},\"cores\":0}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("core_count_too_small",
              stringAt(parseBody(response.body), {"error", "code"}));
    response =
        post(port_, "{\"scheduler\":\"fcfs\",\"workload\":{},\"cores\":65}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("core_count_too_large",
              stringAt(parseBody(response.body), {"error", "code"}));
    response = post(port_,
                    "{\"scheduler\":\"fcfs\",\"workload\":{},\"cores\":"
                    "\"2\"}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("invalid_cores",
              stringAt(parseBody(response.body), {"error", "code"}));
}

TEST_F(ApiHttpTest, QuantumValidationErrors) {
    HttpRawResponse response =
        post(port_, "{\"scheduler\":\"rr\",\"workload\":{},\"quantum\":0}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("invalid_quantum",
              stringAt(parseBody(response.body), {"error", "code"}));
    response = post(port_, "{\"scheduler\":\"phase17\",\"workload\":{},"
                           "\"quantum\":5}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("quantum_requires_round_robin",
              stringAt(parseBody(response.body), {"error", "code"}));
}

TEST_F(ApiHttpTest, MetadataValidationErrors) {
    HttpRawResponse response =
        post(port_, "{\"scheduler\":\"fcfs\",\"workload\":{},\"metadata\":"
                    "{\"a\":5}}");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("invalid_metadata",
              stringAt(parseBody(response.body), {"error", "code"}));
}

TEST_F(ApiHttpTest, UnknownFieldsAreRejected) {
    const HttpRawResponse response =
        post(port_, "{\"scheduler\":\"fcfs\",\"workload\":{},\"bogus\":1}");
    EXPECT_EQ(400, response.status);
    const JsonValue document = parseBody(response.body);
    EXPECT_EQ("unknown_field", stringAt(document, {"error", "code"}));
    EXPECT_EQ("bogus", stringAt(document, {"error", "field"}));
}

// ---------------------------------------------------------------------------
// Error envelope shape
// ---------------------------------------------------------------------------

TEST_F(ApiHttpTest, ErrorEnvelopeHasExactlyFourKeys) {
    const HttpRawResponse response =
        post(port_, "{\"workload\":{}}");
    ASSERT_EQ(400, response.status);
    const JsonValue document = parseBody(response.body);
    const JsonValue* error = at(document, {"error"});
    ASSERT_NE(nullptr, error);
    ASSERT_TRUE(error->isObject());
    const std::vector<std::string>& keys = error->keys();
    ASSERT_EQ(4, keys.size());
    EXPECT_EQ("code", keys[0]);
    EXPECT_EQ("category", keys[1]);
    EXPECT_EQ("message", keys[2]);
    EXPECT_EQ("field", keys[3]);
    EXPECT_EQ("validation", stringAt(document, {"error", "category"}));
    EXPECT_FALSE(stringAt(document, {"error", "message"})->empty());
}

// ---------------------------------------------------------------------------
// Transport-level behavior
// ---------------------------------------------------------------------------

TEST_F(ApiHttpTest, ContentTypeIsEnforced) {
    HttpRawResponse response = post(port_, "{}", false);
    EXPECT_EQ(415, response.status);
    EXPECT_EQ("unsupported_media_type",
              stringAt(parseBody(response.body), {"error", "code"}));
    response = post(port_, "{}", true, "text/plain");
    EXPECT_EQ(415, response.status);
    EXPECT_EQ("unsupported_media_type",
              stringAt(parseBody(response.body), {"error", "code"}));
    response = post(port_, referenceRequest(), true,
                    "Application/JSON; charset=utf-8");
    EXPECT_EQ(200, response.status) << response.body;
}

TEST_F(ApiHttpTest, MalformedJsonIsRejected) {
    HttpRawResponse response = post(port_, "{bad");
    ASSERT_EQ(400, response.status);
    EXPECT_EQ("malformed_json",
              stringAt(parseBody(response.body), {"error", "code"}));
    EXPECT_EQ("request",
              stringAt(parseBody(response.body), {"error", "category"}));
    response = post(port_, "");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("malformed_json",
              stringAt(parseBody(response.body), {"error", "code"}));
    response = post(port_, "{\"a\":1} trailing");
    EXPECT_EQ(400, response.status);
    EXPECT_EQ("malformed_json",
              stringAt(parseBody(response.body), {"error", "code"}));
}

TEST_F(ApiHttpTest, MissingContentLengthIsRejected) {
    const std::string raw =
        "POST /experiments HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Content-Type: application/json\r\n"
        "\r\n"
        "{}";
    const HttpRawResponse response = sendRaw(port_, raw);
    EXPECT_EQ(411, response.status);
    EXPECT_EQ("length_required",
              stringAt(parseBody(response.body), {"error", "code"}));
}

TEST_F(ApiHttpTest, InvalidContentLengthIsRejected) {
    const std::string raw =
        "POST /experiments HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: abc\r\n"
        "\r\n";
    const HttpRawResponse response = sendRaw(port_, raw);
    EXPECT_EQ(400, response.status);
}

TEST_F(ApiHttpTest, TransferEncodingIsRejected) {
    const std::string raw =
        "POST /experiments HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Content-Type: application/json\r\n"
        "Transfer-Encoding: chunked\r\n"
        "Content-Length: 2\r\n"
        "\r\n"
        "{}";
    const HttpRawResponse response = sendRaw(port_, raw);
    EXPECT_EQ(400, response.status);
}

TEST_F(ApiHttpTest, OversizedBodyIsRejected) {
    const std::string raw =
        "POST /experiments HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: 9000000\r\n"
        "\r\n";
    const HttpRawResponse response = sendRaw(port_, raw);
    EXPECT_EQ(413, response.status);
    EXPECT_EQ("payload_too_large",
              stringAt(parseBody(response.body), {"error", "code"}));
}

TEST_F(ApiHttpTest, OversizedHeaderBlockIsRejected) {
    std::string raw = "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\n";
    for (int i = 0; i < 6; ++i) {
        raw += "X-Filler-" + std::to_string(i) + ": " +
               std::string(3000, 'a') + "\r\n";
    }
    const HttpRawResponse response = sendRaw(port_, raw);
    EXPECT_EQ(431, response.status);
    EXPECT_EQ("header_too_large",
              stringAt(parseBody(response.body), {"error", "code"}));
}

TEST_F(ApiHttpTest, MalformedRequestLinesAreRejected) {
    HttpRawResponse response =
        sendRaw(port_, "BOGUS\r\n\r\n");
    EXPECT_EQ(400, response.status);
    response =
        sendRaw(port_, "GET /health HTTP/1.0\r\n\r\n");
    EXPECT_EQ(400, response.status);
    response =
        sendRaw(port_, "GET  /health HTTP/1.1\r\n\r\n");
    EXPECT_EQ(400, response.status);
    response =
        sendRaw(port_, "GET /health HTTP/1.1 extra\r\n\r\n");
    EXPECT_EQ(400, response.status);
}

// ---------------------------------------------------------------------------
// Determinism and robustness
// ---------------------------------------------------------------------------

TEST_F(ApiHttpTest, ResponsesAreDeterministic) {
    const HttpRawResponse first = post(port_, referenceRequest());
    const HttpRawResponse second = post(port_, referenceRequest());
    ASSERT_EQ(200, first.status);
    ASSERT_EQ(200, second.status);
    // The experiment correlation identity is unique per run by design;
    // strip it before comparing the authoritative documents.
    const JsonValue firstDocument = parseBody(first.body);
    const JsonValue secondDocument = parseBody(second.body);
    JsonValue firstNormalized = firstDocument;
    firstNormalized.put("experiment_id", JsonValue::makeString("EXP-000"));
    JsonValue secondNormalized = secondDocument;
    secondNormalized.put("experiment_id", JsonValue::makeString("EXP-000"));
    EXPECT_EQ(firstNormalized.serialize(), secondNormalized.serialize());
    EXPECT_EQ(firstNormalized.serialize().size(),
              secondNormalized.serialize().size());
    // Distinct identities prove the correlation layer increments.
    EXPECT_NE(stringAt(firstDocument, {"experiment_id"}),
              stringAt(secondDocument, {"experiment_id"}));
}

TEST_F(ApiHttpTest, ServerStaysHealthyAfterErrors) {
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(400, post(port_, "{bad").status);
        EXPECT_EQ(404, get(port_, "/nope").status);
        EXPECT_EQ(405, get(port_, "/experiments").status);
    }
    const HttpRawResponse health = get(port_, "/health");
    EXPECT_EQ(200, health.status);
    EXPECT_EQ("{\"status\":\"ok\"}\n", health.body);
}

TEST_F(ApiHttpTest, ServerStopsAndRestarts) {
    server_.stop();
    std::string error;
    ASSERT_TRUE(server_.start(
        [this](const HttpRequest& request) {
            return controller_.handle(request);
        },
        error));
    port_ = server_.boundPort();
    EXPECT_EQ(200, get(port_, "/health").status);
    EXPECT_EQ(200, post(port_, referenceRequest()).status);
}

} // namespace
} // namespace api
} // namespace ahs
