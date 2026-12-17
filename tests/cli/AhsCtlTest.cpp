#include "../ProcessCapture.h"
#include <gtest/gtest.h>

#include "src/api/SocketPlatform.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <sys/wait.h>
#endif

#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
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
    ahs::net::initialize();
    const ahs::net::Socket sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = inet_addr("127.0.0.1");
    address.sin_port = 0;
    bind(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    sockaddr_in bound{};
    ahs::net::SocketLength length = sizeof(bound);
    getsockname(sock, reinterpret_cast<sockaddr*>(&bound), &length);
    const std::uint16_t port = ntohs(bound.sin_port);
    ahs::net::closeSocket(sock);
    return port;
}

bool healthCheck(std::uint16_t port) {
    const ahs::net::Socket sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == ahs::net::invalidSocket) {
        return false;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    const int timeoutMs = 1000;
    ahs::net::setTimeout(sock, SO_RCVTIMEO, timeoutMs);
    if (connect(sock, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)) == ahs::net::socketError) {
        ahs::net::closeSocket(sock);
        return false;
    }
    const std::string request =
        "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    ahs::net::sendBytes(sock, request.data(), static_cast<int>(request.size()), 0);
    std::string response;
    char buffer[4096];
    for (;;) {
        const int rc = ahs::net::receiveBytes(sock, buffer, sizeof(buffer), 0);
        if (rc <= 0) {
            break;
        }
        response.append(buffer, static_cast<std::size_t>(rc));
    }
    ahs::net::closeSocket(sock);
    return response.find("{\"status\":\"ok\"}") != std::string::npos;
}

class ApiServerGuard {
public:
    explicit ApiServerGuard(const std::string& dataDir) {
        port_ = findFreePort();
#ifdef _WIN32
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
                            CREATE_NO_WINDOW, nullptr, dataDir.c_str(), &startup,
                            &process)) {
            throw std::runtime_error(
                "could not spawn AHS-RTOS-API: " +
                std::to_string(GetLastError()));
        }
        process_ = process.hProcess;
        CloseHandle(process.hThread);
#else
        const auto port = std::to_string(port_);
        process_ = fork();
        if (process_ == 0) {
            if (chdir(dataDir.c_str()) != 0) _exit(126);
            execl(AHS_RTOS_API_BINARY, AHS_RTOS_API_BINARY, port.c_str(), nullptr);
            _exit(127);
        }
        if (process_ < 0) throw std::runtime_error("could not fork AHS-RTOS-API");
#endif

        // Poll /health until the server is ready or timing out.
        bool ready = false;
        for (int attempt = 0; attempt < 160; ++attempt) {
#ifdef _WIN32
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
#else
            int status = 0;
            if (waitpid(process_, &status, WNOHANG) == process_) {
                process_ = -1;
                throw std::runtime_error("AHS-RTOS-API exited before responding to health checks");
            }
#endif
            if (healthCheck(port_)) {
                ready = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(125));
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
#ifdef _WIN32
        if (process_ != nullptr) {
            TerminateProcess(process_, 0);
            WaitForSingleObject(process_, 5000);
            CloseHandle(process_);
            process_ = nullptr;
        }
#else
        if (process_ > 0) {
            kill(process_, SIGKILL);
            while (waitpid(process_, nullptr, 0) < 0 && errno == EINTR) {}
            process_ = -1;
        }
#endif
    }

    std::uint16_t port_ = 0;
#ifdef _WIN32
    HANDLE process_ = nullptr;
#else
    pid_t process_ = -1;
#endif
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
#ifdef _WIN32
    const auto process = GetCurrentProcessId();
#else
    const auto process = getpid();
#endif
    const auto dir = std::filesystem::temp_directory_path() /
        ("ahsctl_test_" + std::to_string(process) + "_" + std::to_string(counter++));
    std::filesystem::create_directory(dir);
    return dir.string();
}

CommandResult runCtl(const std::string& args, const std::string& stateDir,
                     const std::string& apiUrl = "") {
    const std::string command =
        ahs::test::executableCommand(AHS_CTL_BINARY) + " --state-dir \"" +
        stateDir + "\"" +
        (apiUrl.empty() ? "" : " --api-url " + apiUrl) + " " + args;

    FILE* pipe = ahs::test::openCommand(command);
    CommandResult result;
    if (pipe == nullptr) {
        return result;
    }
    char buffer[4096];
    while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
        result.output += buffer;
    }
    result.exitCode = ahs::test::closeCommand(pipe);
    return result;
}

std::string urlFor(std::uint16_t port) {
    return "http://127.0.0.1:" + std::to_string(port);
}

}  // namespace

class AhsCtlSuite : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        g_apiDir = uniqueStateDir();
        g_server = new ApiServerGuard(g_apiDir);
    }

    static void TearDownTestSuite() {
        delete g_server;
        g_server = nullptr;
        std::error_code ec;
        std::filesystem::remove_all(g_apiDir, ec);
        g_apiDir.clear();
    }

    void SetUp() override { stateDir_ = uniqueStateDir(); }

    void TearDown() override {
        std::error_code ec;
        std::filesystem::remove_all(stateDir_, ec);
    }

    std::string stateDir() const { return stateDir_; }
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

    static std::string g_apiDir;
    std::string stateDir_;
};

std::string AhsCtlSuite::g_apiDir;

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

TEST_F(AhsCtlSuite, CaptureImportChecksVersionBeforeReplacingStagedTasks) {
    const auto path = std::filesystem::path(stateDir()) / "capture.json";
    const std::string importCommand = "task import \"" + path.string() + "\"";
    const std::string rest = R"(,"capture_id":"0123456789abcdef01234567","tick_ns":1000000,"tasks":[{"id":9,"arrival":0,"priority":1,"deadline":30,"period":50,"wcet":0,"criticality":"soft","phases":[{"type":"CPU","duration":3}]}]})";
    {
        std::ofstream file(path);
        file << R"({"version":1)" << rest;
    }
    const auto imported = runCtl(importCommand, stateDir(), apiUrl());
    ASSERT_EQ(0, imported.exitCode) << imported.output;
    EXPECT_NE(std::string::npos, imported.output.find("Imported 1 tasks"));
    {
        std::ofstream file(path);
        file << R"({"version":999)" << rest;
    }
    const auto rejected = runCtl(importCommand, stateDir(), apiUrl());
    EXPECT_NE(0, rejected.exitCode);
    const auto staged = runCtl("task list", stateDir(), apiUrl());
    EXPECT_NE(std::string::npos, staged.output.find("T9 CREATED"));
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

TEST_F(AhsCtlSuite, SchedulerAnalyzeReportsAllAnalyzers) {
    stageDemoTasks();
    const auto result = runCtl("scheduler analyze", stateDir(), apiUrl());
    ASSERT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("SCHEDULER ANALYSIS"), std::string::npos);
    EXPECT_NE(result.output.find("EDF"), std::string::npos);
    EXPECT_NE(result.output.find("RM"), std::string::npos);
    EXPECT_NE(result.output.find("G-EDF"), std::string::npos);
    EXPECT_NE(result.output.find("Utilization"), std::string::npos);
    EXPECT_EQ(result.output.find("RECOMMENDED"), std::string::npos);
}

TEST_F(AhsCtlSuite, ReportUsesTheSameComparisonQuantumAsAnalyze) {
    ASSERT_EQ(0, runCtl("task clear", stateDir(), apiUrl()).exitCode);
    ASSERT_EQ(0, runCtl("task create --id 1 --arrival 0 --deadline 0 --priority 0 --phases cpu:8",
                       stateDir(), apiUrl()).exitCode);
    for (int id = 2; id <= 4; ++id) {
        const int arrival = id == 2 ? 1 : id + 6;
        ASSERT_EQ(0, runCtl("task create --id " + std::to_string(id) + " --arrival " +
                           std::to_string(arrival) + " --deadline 0 --priority 0 --phases cpu:1",
                           stateDir(), apiUrl()).exitCode);
    }
    ASSERT_EQ(0, runCtl("experiment run --scheduler auto --cores 1 --quantum 2",
                       stateDir(), apiUrl()).exitCode);

    const std::string settings = " --cores 1 --quantum 8";
    for (const std::string command : {"scheduler analyze", "report"}) {
        const auto result = runCtl(command + settings, stateDir(), apiUrl());
        ASSERT_EQ(0, result.exitCode) << result.output;
        EXPECT_NE(result.output.find("Scheduler : Round Robin (Q=4)"), std::string::npos)
            << command << '\n' << result.output;
        EXPECT_NE(runCtl(command + " --quantum 2junk", stateDir(), apiUrl()).exitCode, 0);
    }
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

TEST_F(AhsCtlSuite, AutoSelectionUsesDeclaredDeadlineCriticality) {
    struct Case {
        std::string first;
        std::string second;
        std::string winner;
        std::string classes;
        int hardMisses;
        int tardiness;
    };
    const Case cases[] = {
        {"hard", "soft", "FCFS", "1 hard, 1 soft", 0, 3},
        {"soft", "hard", "EDF", "1 hard, 1 soft", 0, 1},
        {"hard", "hard", "EDF", "2 hard, 0 soft", 1, 0},
    };
    for (const auto& test : cases) {
        SCOPED_TRACE(test.first + "/" + test.second);
        ASSERT_EQ(0, runCtl("task clear", stateDir(), apiUrl()).exitCode);
        ASSERT_EQ(0, runCtl("task create --id 1 --arrival 0 --deadline 3 "
                           "--priority 0 --cpu 3 --criticality " + test.first,
                           stateDir(), apiUrl()).exitCode);
        ASSERT_EQ(0, runCtl("task create --id 2 --arrival 0 --deadline 1 "
                           "--priority 0 --cpu 1 --criticality " + test.second,
                           stateDir(), apiUrl()).exitCode);
        const auto classified = runCtl("workload classify --cores 1", stateDir(), apiUrl());
        ASSERT_EQ(0, classified.exitCode) << classified.output;
        EXPECT_NE(classified.output.find("Deadline classes: " + test.classes), std::string::npos);

        const auto run = runCtl("experiment run --scheduler auto --cores 1 --quantum 2",
                                stateDir(), apiUrl());
        ASSERT_EQ(0, run.exitCode) << run.output;
        EXPECT_NE(run.output.find("Deadline classes: " + test.classes), std::string::npos);
        EXPECT_NE(run.output.find("Scheduler : " + test.winner), std::string::npos);
        EXPECT_NE(run.output.find("Executed scheduler : " + test.winner), std::string::npos);
        EXPECT_NE(run.output.find("Hard deadline misses: " + std::to_string(test.hardMisses)),
                  std::string::npos);
        EXPECT_NE(run.output.find("Soft deadline tardiness: " + std::to_string(test.tardiness)),
                  std::string::npos);

        for (const std::string command : {"experiment status", "report"}) {
            const auto saved = runCtl(command, stateDir(), apiUrl());
            ASSERT_EQ(0, saved.exitCode) << saved.output;
            EXPECT_NE(saved.output.find("Executed scheduler : " + test.winner), std::string::npos);
            if (command == "report") {
                EXPECT_NE(saved.output.find("Deadline classes: " + test.classes), std::string::npos);
                EXPECT_NE(saved.output.find("Scheduler : " + test.winner), std::string::npos);
            }
        }
    }
}

TEST_F(AhsCtlSuite, StoredExperimentCommandsUseTheConfiguredApi) {
    struct RestoreWorkingDirectory {
        std::filesystem::path path = std::filesystem::current_path();
        ~RestoreWorkingDirectory() {
            std::error_code error;
            std::filesystem::current_path(path, error);
        }
    } restore;
    std::filesystem::current_path(stateDir());
    stageDemoTasks();

    const auto run = runCtl("experiment run --scheduler fcfs --cores 2", stateDir(), apiUrl());
    ASSERT_EQ(0, run.exitCode) << run.output;
    const std::string prefix = "Experiment : ";
    const auto start = run.output.find(prefix);
    ASSERT_NE(start, std::string::npos) << run.output;
    const auto first = start + prefix.size();
    const std::string id = run.output.substr(first, run.output.find_first_of("\r\n", first) - first);
    ASSERT_TRUE(id.starts_with("EXP-")) << run.output;
    ASSERT_FALSE(std::filesystem::exists("experiments"));

    for (const auto& [command, evidence] : std::vector<std::pair<std::string, std::string>>{
            {"list", id},
            {"show " + id, "WorkloadHash"},
            {"validate " + id, "engine_rerun_performed"},
            {"replay " + id, "Ordered trace    : VERIFIED"}}) {
        const auto result = runCtl("experiment " + command, stateDir(), apiUrl());
        EXPECT_EQ(0, result.exitCode) << command << '\n' << result.output;
        EXPECT_NE(result.output.find(evidence), std::string::npos) << result.output;
    }
    const auto missing = runCtl("experiment show EXP-UNKNOWN", stateDir(), apiUrl());
    EXPECT_NE(0, missing.exitCode) << missing.output;
    EXPECT_NE(missing.output.find("not_found"), std::string::npos) << missing.output;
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
    ASSERT_EQ(0, all.exitCode);
    ASSERT_EQ(0, tail.exitCode);
    const auto events = [](const std::string& output) {
        std::vector<std::string> records;
        std::istringstream lines(output);
        for (std::string line; std::getline(lines, line);) {
            if (line.starts_with("sequence=")) records.emplace_back();
            else if (!records.empty()) records.back() += line + '\n';
        }
        return records;
    };
    const auto fullEvents = events(all.output);
    const auto tailEvents = events(tail.output);
    ASSERT_GT(fullEvents.size(), 2u);
    EXPECT_EQ(tailEvents, (std::vector<std::string>{fullEvents.end() - 2, fullEvents.end()}));
}

TEST_F(AhsCtlSuite, BenchmarkRejectsInvalidOptionsBeforeExecution) {
    for (const auto* options : {"run --cores 1,bad", "run --reps 2147483647",
                                "run --tasks 3extra", "run --remote --util inf",
                                "run --unknown yes", "replay --id BM-SAVED"}) {
        SCOPED_TRACE(options);
        const auto outcome = runCtl(std::string("benchmark ") + options, stateDir(), apiUrl());
        EXPECT_NE(outcome.exitCode, 0);
        EXPECT_NE(outcome.output.find("Invalid"), std::string::npos);
    }
}

TEST_F(AhsCtlSuite, RemoteBenchmarkShowsFractionalMeanAndVerifiedReplay) {
    const auto result = runCtl(
        "benchmark run --remote --id BM-PRECISION --profile balanced "
        "--schedulers fcfs,balanced-hybrid --cores 2,4 --seeds 42 --reps 2 --tasks 4",
        stateDir(), apiUrl());
    ASSERT_EQ(0, result.exitCode) << result.output;
    EXPECT_NE(result.output.find("32.50"), std::string::npos) << result.output;
    EXPECT_NE(result.output.find("Hybrid (Balanced) "), std::string::npos) << result.output;
    EXPECT_NE(result.output.find("Summary: total=8 valid=8"), std::string::npos) << result.output;
    EXPECT_NE(result.output.find("Overall            : PASS"), std::string::npos) << result.output;
}

TEST_F(AhsCtlSuite, RejectsMalformedApiUrl) {
    for (const auto* url : {"https://127.0.0.1:8080", "http://127.0.0.1:8080extra"}) {
        const auto outcome = runCtl("benchmark profiles", stateDir(), url);
        EXPECT_EQ(outcome.exitCode, 1);
        EXPECT_NE(outcome.output.find("invalid --api-url"), std::string::npos);
    }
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
// Comparison (deterministic measured-value ranking, real API runs)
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
