#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#endif

#include "../application/ExperimentService.h"
#include "ApiController.h"
#include "HttpServer.h"
#include "RequestMapper.h"

/*
 * Phase 20 API server executable.
 *
 * Usage: AHS-RTOS-API [port]
 *
 * Binds 127.0.0.1:port (default 8080) and serves:
 *
 *   GET  /health       -> {"status":"ok"}
 *   POST /experiments  -> Phase 18 JSON result or a structured error
 *
 * The server runs until Ctrl+C / the console window is closed, then
 * shuts down cleanly.
 */
namespace {

std::atomic<ahs::api::HttpServer*> gServer{nullptr};

#ifdef _WIN32
BOOL WINAPI consoleHandler(DWORD event) {
    switch (event) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
            if (ahs::api::HttpServer* server = gServer.load()) {
                server->stop();
            }
            return TRUE;
        default:
            return FALSE;
    }
}
#else
volatile std::sig_atomic_t shutdownRequested = 0;
void signalHandler(int) { shutdownRequested = 1; }
#endif

bool parsePort(const char* text, std::uint16_t& port) {
    if (text == nullptr || *text == '\0') {
        return false;
    }
    unsigned long value = 0;
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        value = value * 10 + static_cast<unsigned long>(*p - '0');
        if (value > 65535) {
            return false;
        }
    }
    if (value == 0) {
        return false;
    }
    port = static_cast<std::uint16_t>(value);
    return true;
}

void printUsage() {
    std::fprintf(stderr,
                 "Usage: AHS-RTOS-API [port]\n"
                 "  port   TCP port to listen on 127.0.0.1 (1-65535, "
                 "default 8080)\n");
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 2) {
        printUsage();
        return 2;
    }
    std::uint16_t port = 8080;
    if (argc == 2 && !parsePort(argv[1], port)) {
        printUsage();
        return 2;
    }

    ahs::api::HttpServer::Settings settings;
    settings.port = port;

    ahs::app::ExperimentService service;
    ahs::api::RequestMapper mapper;
    ahs::api::ApiController controller(service, mapper);
    ahs::api::HttpServer server(settings);

    std::string error;
    if (!server.start(
            [&controller](const ahs::api::HttpRequest& request) {
                return controller.handle(request);
            },
            error)) {
        std::fprintf(stderr, "AHS-RTOS-API: %s\n", error.c_str());
        return 1;
    }

    std::printf("AHS-RTOS-API listening on 127.0.0.1:%u\n",
                static_cast<unsigned>(server.boundPort()));
    std::fflush(stdout);

    gServer.store(&server);
#ifdef _WIN32
    SetConsoleCtrlHandler(consoleHandler, TRUE);
#else
    std::signal(SIGINT, signalHandler);
    std::signal(SIGTERM, signalHandler);
#endif

    while (server.running()) {
#ifdef _WIN32
        Sleep(100);
#else
        if (shutdownRequested) {
            server.stop();
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
#endif
    }
    std::printf("AHS-RTOS-API stopped.\n");
    return 0;
}
