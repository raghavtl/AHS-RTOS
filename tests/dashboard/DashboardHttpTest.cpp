#include "src/api/SocketPlatform.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <string>

#include "src/api/ApiController.h"
#include "src/api/HttpServer.h"
#include "src/application/ExperimentService.h"

// -----------------------------------------------------------------------------
// Phase 21 dashboard HTTP integration tests.
//
// The dashboard is hosted by the same Phase 20 server: GET / serves the
// SPA shell, GET /assets/<name> serves whitelisted static files.  These
// tests run real TCP traffic against the in-process server and verify:
//   * the page and every whitelisted asset are served (200, right
//     content-type, content-length, connection headers);
//   * unknown / traversal asset names are rejected (404);
//   * the Phase 20 API surface (health, experiments) is untouched;
//   * the values the page receives still match the authoritative engine
//     numbers through the full HTTP round trip.
// -----------------------------------------------------------------------------

namespace ahs {
namespace api {
namespace {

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

HttpRawResponse post(std::uint16_t port, const std::string& body) {
    const std::string raw =
        "POST /experiments HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "Content-Type: application/json\r\n"
        "Connection: close\r\n"
        "Content-Length: " +
        std::to_string(body.size()) + "\r\n\r\n" + body;
    return sendRaw(port, raw);
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

// ---------------------------------------------------------------------------
// Fixture: in-process server on an ephemeral loopback port
// ---------------------------------------------------------------------------

class DashboardHttpTest : public ::testing::Test {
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
// Dashboard page
// ---------------------------------------------------------------------------

TEST_F(DashboardHttpTest, DashboardPageIsServedAtRoot) {
    const HttpRawResponse response = get(port_, "/");
    ASSERT_EQ(200, response.status) << response.body;
    EXPECT_EQ("OK", response.reason);
    EXPECT_EQ("text/html; charset=utf-8",
              response.headers.at("content-type"));
    EXPECT_EQ("close", response.headers.at("connection"));
    EXPECT_EQ(std::to_string(response.body.size()),
              response.headers.at("content-length"));
    EXPECT_TRUE(contains(response.body, "<!DOCTYPE html>"));
    EXPECT_TRUE(contains(response.body, "AHS-RTOS Dashboard"));
    ASSERT_TRUE(contains(response.body, "/assets/styles.css"));
    EXPECT_TRUE(contains(response.body, "view-overview"));
    EXPECT_TRUE(contains(response.body, "view-summary"));
}

TEST_F(DashboardHttpTest, DashboardPageIgnoresQueryString) {
    const HttpRawResponse response = get(port_, "/?tab=overview");
    ASSERT_EQ(200, response.status);
    EXPECT_TRUE(contains(response.body, "<!DOCTYPE html>"));
}

// ---------------------------------------------------------------------------
// Whitelisted assets
// ---------------------------------------------------------------------------

TEST_F(DashboardHttpTest, StylesheetIsServed) {
    const HttpRawResponse response = get(port_, "/assets/styles.css");
    ASSERT_EQ(200, response.status) << response.body;
    EXPECT_EQ("text/css; charset=utf-8",
              response.headers.at("content-type"));
    EXPECT_TRUE(contains(response.body, "--bg"));
    EXPECT_TRUE(contains(response.body, "status-strip"));
}

TEST_F(DashboardHttpTest, JavascriptModulesAreServedWithJsContentType) {
    const char* assets[] = {"client.js", "model.js", "render.js",
                            "main.js", "live-work.js"};
    for (const char* asset : assets) {
        const HttpRawResponse response =
            get(port_, std::string("/assets/js/") + asset);
        ASSERT_EQ(200, response.status)
            << asset << ": " << response.body;
        EXPECT_EQ("application/javascript; charset=utf-8",
                  response.headers.at("content-type"))
            << asset;
    }
}

TEST_F(DashboardHttpTest, AssetsCarryCorrectLengthHeaders) {
    const HttpRawResponse response = get(port_, "/assets/js/model.js");
    ASSERT_EQ(200, response.status);
    EXPECT_EQ(std::to_string(response.body.size()),
              response.headers.at("content-length"));
    EXPECT_EQ("close", response.headers.at("connection"));
}

// ---------------------------------------------------------------------------
// Whitelist enforcement
// ---------------------------------------------------------------------------

TEST_F(DashboardHttpTest, UnknownAssetsAreNotFound) {
    EXPECT_EQ(404, get(port_, "/assets/nope.js").status);
    EXPECT_EQ(404, get(port_, "/assets/").status);
    EXPECT_EQ(404, get(port_, "/assets").status);
    EXPECT_EQ(404, get(port_, "/assets/js/main.css").status);
    EXPECT_EQ(404, get(port_, "/assets/js/client.js.bak").status);
}

TEST_F(DashboardHttpTest, TraversalPathsAreNotServed) {
    EXPECT_EQ(404, get(port_, "/assets/../CMakeLists.txt").status);
    EXPECT_EQ(404, get(port_, "/assets/..%2F..%2FCMakeLists.txt").status);
    EXPECT_EQ(404, get(port_, "/assets/js/../styles.css").status);
    EXPECT_EQ(404, get(port_, "/assets/main.js/../../index.html").status);
}

TEST_F(DashboardHttpTest, ApiSurfaceIsUntouched) {
    EXPECT_EQ(200, get(port_, "/health").status);
    EXPECT_EQ(404, get(port_, "/nope").status);
    EXPECT_EQ(405, get(port_, "/experiments").status);
}

// ---------------------------------------------------------------------------
// Authoritative values still flow end to end
// ---------------------------------------------------------------------------

TEST_F(DashboardHttpTest, ReferenceExperimentValuesStillFlow) {
    const std::string request =
        std::string("{") +
        "\"scheduler\":\"phase17\",\"cores\":2,"
        "\"workload\":{\"file\":\"examples/workloads/basic_workload.txt\"}}";
    const HttpRawResponse response = post(port_, request);
    ASSERT_EQ(200, response.status) << response.body;
    // T2 preempts T3 at tick 5 and completes at 10. T3's resumed CPU burst
    // finishes at 9, followed by IO 9–15, CPU 15–20, IO 20–22 and CPU 22–25.
    // The two cores supply 50 ticks, of which 28 are busy.
    EXPECT_TRUE(contains(response.body, "\"task_count\":3"));
    EXPECT_TRUE(contains(response.body, "\"cpu_demand\":28"));
    EXPECT_TRUE(contains(response.body, "\"io_demand\":12"));
    EXPECT_TRUE(contains(response.body, "\"1\":15"));
    EXPECT_TRUE(contains(response.body, "\"2\":10"));
    EXPECT_TRUE(contains(response.body, "\"3\":25"));
    EXPECT_TRUE(contains(response.body, "\"cpu_busy_time\":28"));
    EXPECT_TRUE(contains(response.body, "\"cpu_idle_time\":22"));
    EXPECT_TRUE(contains(response.body, "\"capacity_utilization\":0.56"));
    EXPECT_TRUE(contains(response.body, "\"migrations\":1"));
    EXPECT_TRUE(contains(response.body, "\"verdict\":\"CONSISTENT\""));
    EXPECT_TRUE(contains(response.body, "\"all_met\":true"));
}

TEST_F(DashboardHttpTest, ExperimentAndDashboardRoundTripIsStable) {
    const HttpRawResponse page = get(port_, "/");
    EXPECT_EQ(200, page.status);
    const std::string request =
        "{"
        "\"scheduler\":\"phase17\",\"cores\":2,"
        "\"workload\":{\"file\":\"examples/workloads/basic_workload.txt\"}}";
    const HttpRawResponse first = post(port_, request);
    const HttpRawResponse second = post(port_, request);
    ASSERT_EQ(200, first.status);
    ASSERT_EQ(200, second.status);
    // Each successful registration consumes a unique EXP-### identity by
    // design; the two documents must otherwise be byte-identical.
    {
        ahs::api::JsonParseError unused;
        ahs::api::JsonValue firstDocument;
        ASSERT_TRUE(ahs::api::parseJson(first.body, firstDocument, unused));
        ahs::api::JsonValue secondDocument;
        ASSERT_TRUE(ahs::api::parseJson(second.body, secondDocument, unused));
        firstDocument.put("experiment_id",
                          ahs::api::JsonValue::makeString("EXP-000"));
        secondDocument.put("experiment_id",
                           ahs::api::JsonValue::makeString("EXP-000"));
        EXPECT_EQ(firstDocument.serialize(), secondDocument.serialize());
    }
    EXPECT_EQ(200, get(port_, "/assets/js/main.js").status);
}

} // namespace
} // namespace api
} // namespace ahs
