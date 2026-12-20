#include <gtest/gtest.h>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef AHS_RTOS_API_BINARY
#error "AHS_RTOS_API_BINARY must be defined to the AHS-RTOS-API executable path"
#endif

#ifndef AHS_CTL_BINARY
#error "AHS_CTL_BINARY must be defined to the AHS-CTL executable path"
#endif

namespace {

// ---------------------------------------------------------------------------
// AHS-RTOS API server bound to a free loopback port for the suite.
// ---------------------------------------------------------------------------

std::uint16_t findFreePort() {
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    const SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = inet_addr("127.0.0.1");
    address.sin_port = 0;
    bind(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    sockaddr_in bound{};
    int length = sizeof(bound);
    getsockname(sock, reinterpret_cast<sockaddr*>(&bound), &length);
    const std::uint16_t port = ntohs(bound.sin_port);
    closesocket(sock);
    return port;
}

bool healthCheck(std::uint16_t port) {
    const SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        return false;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    const int timeoutMs = 1000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
    if (connect(sock, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)) == SOCKET_ERROR) {
        closesocket(sock);
        return false;
    }
    const std::string request =
        "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    send(sock, request.data(), static_cast<int>(request.size()), 0);
    std::string response;
    char buffer[4096];
    for (;;) {
        const int rc = recv(sock, buffer, sizeof(buffer), 0);
        if (rc <= 0) {
            break;
        }
        response.append(buffer, static_cast<std::size_t>(rc));
    }
    closesocket(sock);
    return response.find("{\"status\":\"ok\"}") != std::string::npos;
}

class ApiServerGuard {
public:
    ApiServerGuard() {
        port_ = findFreePort();
        const std::string command =
            "\"" + std::string(AHS_RTOS_API_BINARY) + "\" " +
            std::to_string(port_);

        std::vector<char> writable(command.begin(), command.end());
        writable.push_back('\0');

        STARTUPINFOA startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION process{};
        if (!CreateProcessA(nullptr, writable.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                            &process)) {
            throw std::runtime_error(
                "could not spawn AHS-RTOS-API: " +
                std::to_string(GetLastError()));
        }
        process_ = process.hProcess;
        CloseHandle(process.hThread);

        // Poll /health until the server is ready or timing out.
        bool ready = false;
        for (int attempt = 0; attempt < 160; ++attempt) {
            if (process_ == nullptr ||
                WAIT_OBJECT_0 ==
                    WaitForSingleObject(process_, 0)) {
                unsigned long code = 0;
                GetExitCodeProcess(process_, &code);
                cleanupProcess();
                throw std::runtime_error(
                    "AHS-RTOS-API exited early with code " +
                    std::to_string(code) + " on port " +
                    std::to_string(port_));
            }
            if (healthCheck(port_)) {
                ready = true;
                break;
            }
            Sleep(125);
        }
        if (!ready) {
            cleanupProcess();
            throw std::runtime_error(
                "AHS-RTOS-API did not come up on port " +
                std::to_string(port_));
        }
    }

    ~ApiServerGuard() {
        cleanupProcess();
    }

    std::uint16_t port() const { return port_; }

private:
    void cleanupProcess() {
        if (process_ != nullptr) {
            TerminateProcess(process_, 0);
            WaitForSingleObject(process_, 5000);
            CloseHandle(process_);
            process_ = nullptr;
        }
    }

    std::uint16_t port_ = 0;
    HANDLE process_ = nullptr;
};

ApiServerGuard* g_server = nullptr;

// ---------------------------------------------------------------------------
// AHS-CTL execution helper (spawned per command; the CLI exits).
// ---------------------------------------------------------------------------

struct CommandResult {
    std::string output;
    int exitCode = -1;
};

std::string uniqueStateDir() {
    static int counter = 0;
    char temp[MAX_PATH + 1] = {};
    GetTempPathA(sizeof(temp), temp);
    const std::string dir =
        std::string(temp) + "ahsctl_test_" + std::to_string(GetCurrentProcessId()) +
        "_" + std::to_string(counter++);
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir;
}

CommandResult runCtl(const std::string& args, const std::string& stateDir,
                     const std::string& apiUrl = "") {
    const std::string command =
        "call \"" + std::string(AHS_CTL_BINARY) + "\" --state-dir \"" +
        stateDir + "\"" +
        (apiUrl.empty() ? "" : " --api-url " + apiUrl) + " " + args;

    FILE* pipe = _popen(command.c_str(), "r");
    CommandResult result;
    if (pipe == nullptr) {
        return result;
    }
    char buffer[4096];
    while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
        result.output += buffer;
    }
    result.exitCode = _pclose(pipe);
    return result;
}

std::string urlFor(std::uint16_t port) {
    return "http://127.0.0.1:" + std::to_string(port);
}

}  // namespace

class AhsCtlSuite : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        g_server = new ApiServerGuard();
        g_stateDir = uniqueStateDir();
    }

    static void TearDownTestSuite() {
        delete g_server;
        g_server = nullptr;
        if (!g_stateDir.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(g_stateDir, ec);
            g_stateDir.clear();
        }
    }

    std::string stateDir() const { return g_stateDir; }
    std::string apiUrl() const { return urlFor(g_server->port()); }

    // Stages the reference demo workload: three tasks with CPU and I/O
    // phases, different priorities, deadlines and arrivals.
    void stageDemoTasks() {
        runCtl("task clear", stateDir(), apiUrl());
        ASSERT_EQ(0, runCtl(
                         "task create --id 1 --arrival 0 --priority 2 "
                         "--deadline 20 --period 20 --wcet 11 "
                         "--phases cpu:8,io:4,cpu:3",
                         stateDir(), apiUrl())
                             .exitCode);
        ASSERT_EQ(0, runCtl(
                         "task create --id 2 --arrival 5 --priority 1 "
                         "--deadline 15 --period 15 --wcet 5 --phases cpu:5",
                         stateDir(), apiUrl())
                             .exitCode);
        ASSERT_EQ(0, runCtl(
                         "task create --id 3 --arrival 2 --priority 3 "
                         "--deadline 25 --period 25 --wcet 20 "
                         "--phases cpu:4,io:6,cpu:5,io:2,cpu:3",
                         stateDir(), apiUrl())
                             .exitCode);
    }

    static std::string g_stateDir;
};

std::string AhsCtlSuite::g_stateDir;

// ---------------------------------------------------------------------------
// Usage / argument handling
// ---------------------------------------------------------------------------

TEST_F(AhsCtlSuite, HelpExitsSuccessfully) {
    const auto result = runCtl("--help", stateDir(), apiUrl());
    EXPECT_EQ(0, result.exitCode);
    EXPECT_NE(result.output.find("Usage:"), std::string::npos);
    EXPECT_NE(result.output.find("task create"), std::string::npos);
    EXPECT_NE(result.output.find("experiment run"), std::string::npos);
    EXPECT_NE(result.output.find("scheduler analyze"), std::string::npos);
    EXPECT_NE(result.output.find("compare"), std::string::npos);
}

TEST_F(AhsCtlSuite, ExperimentRunHelpShowsUsageWithoutStagedTasks) {
    const auto result = runCtl("experiment run --help", stateDir(), apiUrl());
    EXPECT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("Usage: ahsctl experiment run"), std::string::npos);
    EXPECT_EQ(result.output.find("no staged tasks"), std::string::npos);
}

TEST_F(AhsCtlSuite, UnknownCommandFails) {
    const auto result = runCtl("frobnicate", stateDir(), apiUrl());
    EXPECT_NE(0, result.exitCode);
    EXPECT_NE(result.output.find("unknown command"), std::string::npos);
}

TEST_F(AhsCtlSuite, TaskCreateRequiresCoreFields) {
    const auto result =
        runCtl("task create --id 1", stateDir(), apiUrl());
    EXPECT_EQ(1, result.exitCode);
    EXPECT_NE(result.output.find("--arrival"), std::string::npos);
}

TEST_F(AhsCtlSuite, TaskCreateRejectsInvalidPhases) {
    const auto result = runCtl(
        "task create --id 1 --arrival 0 --deadline 20 --priority 2 "
        "--phases wires:8",
        stateDir(), apiUrl());
    EXPECT_NE(0, result.exitCode);
    EXPECT_NE(result.output.find("TASK REJECTED"), std::string::npos);
}

// ---------------------------------------------------------------------------
// Task staging
// ---------------------------------------------------------------------------

TEST_F(AhsCtlSuite, TaskCreateStagesTaskAndListsIt) {
    runCtl("task clear", stateDir(), apiUrl());
    const auto result = runCtl(
        "task create --id 1 --arrival 0 --deadline 20 --priority 2 "
        "--period 20 --wcet 11 --cpu 8 --io 4",
        stateDir(), apiUrl());
    EXPECT_EQ(0, result.exitCode);
    EXPECT_NE(result.output.find("TASK CREATED"), std::string::npos);
    EXPECT_NE(result.output.find("Task       : T1"), std::string::npos);
    EXPECT_NE(result.output.find("CPU Demand : 8"), std::string::npos);
    EXPECT_NE(result.output.find("I/O Demand : 4"), std::string::npos);

    const auto listed = runCtl("task list", stateDir(), apiUrl());
    EXPECT_EQ(0, listed.exitCode);
    EXPECT_NE(listed.output.find("T1 CREATED"), std::string::npos);
}

TEST_F(AhsCtlSuite, DuplicateTaskIdRejected) {
    runCtl("task clear", stateDir(), apiUrl());
    ASSERT_EQ(0, runCtl(
                     "task create --id 1 --arrival 0 --deadline 20 "
                     "--priority 2 --phases cpu:4",
                     stateDir(), apiUrl())
                     .exitCode);
    const auto result = runCtl(
        "task create --id 1 --arrival 0 --deadline 20 --priority 2 "
        "--phases cpu:4",
        stateDir(), apiUrl());
    EXPECT_EQ(3, result.exitCode);
    EXPECT_NE(result.output.find("TASK REJECTED"), std::string::npos);
    EXPECT_NE(result.output.find("duplicate task id"), std::string::npos);
}

TEST_F(AhsCtlSuite, TaskClearRemovesStagedTasks) {
    runCtl("task clear", stateDir(), apiUrl());
    ASSERT_EQ(0, runCtl(
                     "task create --id 1 --arrival 0 --deadline 20 "
                     "--priority 2 --phases cpu:4",
                     stateDir(), apiUrl())
                     .exitCode);
    const auto result = runCtl("task clear", stateDir(), apiUrl());
    EXPECT_EQ(0, result.exitCode);
    const auto listed = runCtl("task list", stateDir(), apiUrl());
    EXPECT_NE(listed.output.find("(no staged tasks)"), std::string::npos);
}

// ---------------------------------------------------------------------------
// Classification and scheduler analysis (engine-produced through the API)
// ---------------------------------------------------------------------------

TEST_F(AhsCtlSuite, WorkloadClassifyReportsEngineClassification) {
    stageDemoTasks();
    const auto result = runCtl("workload classify", stateDir(), apiUrl());
    ASSERT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("WORKLOAD CLASSIFICATION"), std::string::npos);
    EXPECT_NE(result.output.find("CLASS"), std::string::npos);
    EXPECT_NE(result.output.find("Real-time"), std::string::npos);
}

TEST_F(AhsCtlSuite, SchedulerAnalyzeReportsRecommendation) {
    stageDemoTasks();
    const auto result = runCtl("scheduler analyze", stateDir(), apiUrl());
    ASSERT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("SCHEDULER ANALYSIS"), std::string::npos);
    EXPECT_NE(result.output.find("ENGINE-MEASURED COMPARISON"),
              std::string::npos);
    EXPECT_NE(result.output.find("RESULTS"), std::string::npos);
}

TEST_F(AhsCtlSuite, SchedulerAnalyzeUsesExplicitTrialCoreCount) {
    stageDemoTasks();
    const auto run = runCtl("experiment run --scheduler fcfs --cores 4",
                            stateDir(), apiUrl());
    ASSERT_EQ(0, run.exitCode) << run.output;
    EXPECT_NE(run.output.find("Scheduler  : FCFS"), std::string::npos);
    const auto analyze = runCtl("scheduler analyze --cores 2", stateDir(), apiUrl());
    const auto compare = runCtl("compare --cores 2", stateDir(), apiUrl());
    ASSERT_EQ(0, analyze.exitCode) << analyze.output;
    ASSERT_EQ(0, compare.exitCode) << compare.output;
    EXPECT_NE(analyze.output.find("Cores     : 2 (identical for every run)"),
              std::string::npos);
    const auto analyzeResult = analyze.output.find("BEST FOR THIS WORKLOAD");
    const auto compareResult = compare.output.find("BEST FOR THIS WORKLOAD");
    ASSERT_NE(analyzeResult, std::string::npos);
    ASSERT_NE(compareResult, std::string::npos);
    EXPECT_EQ(analyze.output.substr(analyzeResult), compare.output.substr(compareResult));
    EXPECT_EQ(runCtl("scheduler analyze --cores 2x", stateDir(), apiUrl()).exitCode, 1);
}

// ---------------------------------------------------------------------------
// Experiment life cycle and correlation
// ---------------------------------------------------------------------------

TEST_F(AhsCtlSuite, ExperimentRunProducesCorrelatedIdentity) {
    stageDemoTasks();
    const auto result = runCtl(
        "experiment run --scheduler phase17 --cores 2", stateDir(), apiUrl());
    ASSERT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("AHS-RTOS ENGINE"), std::string::npos);
    EXPECT_NE(result.output.find("Experiment : EXP-"), std::string::npos);
    EXPECT_NE(result.output.find("Recorded events"), std::string::npos);

    // The stored result must be directly usable by the operator status path.
    const auto status = runCtl("experiment status", stateDir(), apiUrl());
    ASSERT_EQ(0, status.exitCode) << status.output;
    EXPECT_NE(status.output.find("Experiment : EXP-"), std::string::npos);
    // The recorded document itself carries the same correlation identity.
    const std::string runId = result.output.substr(
        result.output.find("Experiment : EXP-") + 13, 7);
    const std::string statusId = status.output.substr(
        status.output.find("Experiment : EXP-") + 13, 7);
    EXPECT_EQ(runId, statusId);
}

TEST_F(AhsCtlSuite, ExperimentRunJsonOutputsAuthoritativeDocument) {
    stageDemoTasks();
    const auto result = runCtl(
        "experiment run --scheduler phase17 --cores 2 --json", stateDir(),
        apiUrl());
    ASSERT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("\"experiment_id\":\"EXP-"), std::string::npos);
    EXPECT_NE(result.output.find("\"execution\":"), std::string::npos);
    EXPECT_NE(result.output.find("\"events\":["), std::string::npos);
    EXPECT_NE(result.output.find("\"MIGRATED\""), std::string::npos);
    EXPECT_NE(result.output.find("\"per_core\":"), std::string::npos);
}

TEST_F(AhsCtlSuite, SameWorkloadProducesDeterministicExecution) {
    stageDemoTasks();
    const auto first = runCtl(
        "experiment run --scheduler phase17 --cores 2 --json", stateDir(),
        apiUrl());
    ASSERT_EQ(0, first.exitCode) << first.output;
    const auto second = runCtl(
        "experiment run --scheduler phase17 --cores 2 --json", stateDir(),
        apiUrl());
    ASSERT_EQ(0, second.exitCode) << second.output;
    // Identical authoritative numbers (completions, totals, event counts).
    const std::string totalA = first.output.substr(
        first.output.find("\"total_time\":"));
    const std::string totalB = second.output.substr(
        second.output.find("\"total_time\":"));
    EXPECT_EQ(totalA, totalB);
    // Distinct correlation identities across runs.
    const std::string idA = first.output.substr(
        first.output.find("\"experiment_id\":\"") + 17, 7);
    const std::string idB = second.output.substr(
        second.output.find("\"experiment_id\":\"") + 17, 7);
    EXPECT_NE(idA, idB);
}

// ---------------------------------------------------------------------------
// Operator diagnostics
// ---------------------------------------------------------------------------

TEST_F(AhsCtlSuite, CoreStatusShowsPerCoreMetrics) {
    stageDemoTasks();
    ASSERT_EQ(0, runCtl(
                     "experiment run --scheduler phase17 --cores 2",
                     stateDir(), apiUrl())
                     .exitCode);
    const auto result = runCtl("cores status", stateDir(), apiUrl());
    ASSERT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("CORE STATUS"), std::string::npos);
    EXPECT_NE(result.output.find("SIMULATED ENGINE CPU ACTIVITY"),
              std::string::npos);
    EXPECT_NE(result.output.find("Core 0"), std::string::npos);
    EXPECT_NE(result.output.find("Migrations"), std::string::npos);
}

TEST_F(AhsCtlSuite, QueueStatusShowsAuthoritativeQueue) {
    stageDemoTasks();
    ASSERT_EQ(0, runCtl(
                     "experiment run --scheduler phase17 --cores 2",
                     stateDir(), apiUrl())
                     .exitCode);
    const auto result = runCtl("queue status", stateDir(), apiUrl());
    ASSERT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("QUEUE STATUS"), std::string::npos);
    EXPECT_NE(result.output.find("Mode      : global"), std::string::npos);
    EXPECT_NE(result.output.find("Max ready"), std::string::npos);
    EXPECT_NE(result.output.find("MIGRATED"), std::string::npos);
}

TEST_F(AhsCtlSuite, TracePrintsRecordedEvents) {
    stageDemoTasks();
    ASSERT_EQ(0, runCtl(
                     "experiment run --scheduler phase17 --cores 2",
                     stateDir(), apiUrl())
                     .exitCode);
    const auto result = runCtl("trace", stateDir(), apiUrl());
    ASSERT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("TRACE"), std::string::npos);
    EXPECT_NE(result.output.find("sequence="), std::string::npos);
    EXPECT_NE(result.output.find("type="), std::string::npos);
    EXPECT_NE(result.output.find("time="), std::string::npos);
}

TEST_F(AhsCtlSuite, TraceTaskFiltersToOneTask) {
    stageDemoTasks();
    ASSERT_EQ(0, runCtl(
                     "experiment run --scheduler phase17 --cores 2",
                     stateDir(), apiUrl())
                     .exitCode);
    const auto result = runCtl("trace task 1", stateDir(), apiUrl());
    ASSERT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("TRACE TASK T1"), std::string::npos);
    EXPECT_NE(result.output.find("type=COMPLETED"), std::string::npos);
}

TEST_F(AhsCtlSuite, TraceTailLimitsOutput) {
    stageDemoTasks();
    ASSERT_EQ(0, runCtl(
                     "experiment run --scheduler phase17 --cores 2",
                     stateDir(), apiUrl())
                     .exitCode);
    const auto all = runCtl("trace", stateDir(), apiUrl());
    const auto tail = runCtl("trace --tail 2", stateDir(), apiUrl());
    ASSERT_EQ(0, tail.exitCode);
    const auto count = [](const std::string& output) {
        std::size_t occurrences = 0;
        std::size_t at = 0;
        while ((at = output.find("sequence=", at)) != std::string::npos) {
            ++occurrences;
            ++at;
        }
        return occurrences;
    };
    EXPECT_GT(count(all.output), 2u);
    EXPECT_EQ(count(tail.output), 2u);
    EXPECT_LT(tail.output.size(), all.output.size());
}

// ---------------------------------------------------------------------------
// Replay (deterministic, recorded-result based)
// ---------------------------------------------------------------------------

TEST_F(AhsCtlSuite, ReplayIsDeterministicAcrossReplays) {
    stageDemoTasks();
    ASSERT_EQ(0, runCtl(
                     "experiment run --scheduler phase17 --cores 2",
                     stateDir(), apiUrl())
                     .exitCode);
    const auto first = runCtl("replay", stateDir(), apiUrl());
    ASSERT_EQ(0, first.exitCode) << first.output;
    const auto second = runCtl("replay", stateDir(), apiUrl());
    ASSERT_EQ(0, second.exitCode) << second.output;
    EXPECT_EQ(first.output, second.output);
    EXPECT_NE(first.output.find("AHS-RTOS REPLAY"), std::string::npos);
    EXPECT_NE(first.output.find("T=0  ARRIVED"), std::string::npos);
    EXPECT_NE(first.output.find("Deterministic"), std::string::npos);
}

TEST_F(AhsCtlSuite, ReplayStepLimitsEvents) {
    stageDemoTasks();
    ASSERT_EQ(0, runCtl(
                     "experiment run --scheduler phase17 --cores 2",
                     stateDir(), apiUrl())
                     .exitCode);
    const auto step = runCtl("replay --step 1", stateDir(), apiUrl());
    ASSERT_EQ(0, step.exitCode) << step.output;
    EXPECT_NE(step.output.find("(replaying 1)"), std::string::npos);
}

// ---------------------------------------------------------------------------
// Comparison (deterministic weighted scoring, real API runs)
// ---------------------------------------------------------------------------

TEST_F(AhsCtlSuite, CompareRunsSameWorkloadAcrossSchedulers) {
    stageDemoTasks();
    const auto result = runCtl(
        "compare --schedulers fcfs,edf,phase17 --cores 2", stateDir(),
        apiUrl());
    ASSERT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("SCHEDULER COMPARISON"), std::string::npos);
    EXPECT_NE(result.output.find("RESULTS"), std::string::npos);
    EXPECT_NE(result.output.find("BEST FOR THIS WORKLOAD"), std::string::npos);
}

TEST_F(AhsCtlSuite, CompareRequiresAtLeastTwoSchedulers) {
    stageDemoTasks();
    const auto result = runCtl("compare --schedulers fcfs", stateDir(),
                               apiUrl());
    EXPECT_NE(0, result.exitCode);
}

// ---------------------------------------------------------------------------
// Failure paths
// ---------------------------------------------------------------------------

TEST_F(AhsCtlSuite, RunWithNoStagedTasksRejected) {
    runCtl("task clear", stateDir(), apiUrl());
    const auto result = runCtl("experiment run", stateDir(), apiUrl());
    EXPECT_EQ(3, result.exitCode);
    EXPECT_NE(result.output.find("no staged tasks"), std::string::npos);
}

TEST_F(AhsCtlSuite, InvalidSchedulerRejectedByApi) {
    stageDemoTasks();
    const auto result = runCtl(
        "experiment run --scheduler not_a_scheduler", stateDir(), apiUrl());
    EXPECT_NE(0, result.exitCode);
    EXPECT_NE(result.output.find("AHS-RTOS API ERROR"), std::string::npos);
}

TEST_F(AhsCtlSuite, ApiUnreachableReportsTransportError) {
    stageDemoTasks();
    const auto result = runCtl(
        "experiment run --scheduler phase17 --api-url http://127.0.0.1:1",
        stateDir(), "");
    EXPECT_EQ(2, result.exitCode);
    EXPECT_NE(result.output.find("AHS-RTOS API ERROR"), std::string::npos);
}

TEST_F(AhsCtlSuite, StatusWithoutRecordedResultReportsNone) {
    const auto stateDir = uniqueStateDir();
    const auto result = runCtl("status", stateDir, apiUrl());
    EXPECT_EQ(0, result.exitCode);
    EXPECT_NE(result.output.find("NO RECORDED EXPERIMENT"), std::string::npos);
}
