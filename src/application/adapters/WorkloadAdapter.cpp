#include "WorkloadAdapter.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "../../workload/WorkloadParser.h"

namespace ahs {
namespace app {

namespace {

// Mirrors the existing CLI path resolution (main.cpp resolveWorkloadPath):
// try the path as given; on Windows also try next to the executable; and
// finally against the repository source directory when the build defines
// AHS_RTOS_SOURCE_DIR, plus fallback support for environment roots.
std::string resolvePathLikeCli(const std::string& path) {
    {
        std::ifstream probe(path);
        if (probe.good()) {
            return path;
        }
    }
    if (path.empty() || path[0] == '/' || path[0] == '\\' ||
        (path.size() >= 3 && path[1] == ':')) {
        return path;
    }
#ifdef _WIN32
    {
        char modulePath[MAX_PATH];
        const DWORD length = GetModuleFileNameA(NULL, modulePath, MAX_PATH);
        if (length > 0) {
            const std::string directory(modulePath, length);
            const std::size_t slash = directory.find_last_of("\\/");
            if (slash != std::string::npos) {
                const std::string candidate =
                    directory.substr(0, slash) + "\\" + path;
                std::ifstream probe(candidate);
                if (probe.good()) {
                    return candidate;
                }
            }
        }
    }
#endif
#ifdef AHS_RTOS_SOURCE_DIR
    {
        const std::string candidate =
            std::string(AHS_RTOS_SOURCE_DIR) + "/" + path;
        std::ifstream probe(candidate);
        if (probe.good()) {
            return candidate;
        }
    }
#endif
    // Fallback environment check for robust daemon/web execution paths
    const char* envRoot = std::getenv("AHS_WORKLOAD_ROOT");
    if (envRoot != nullptr) {
        const std::string candidate = std::string(envRoot) + "/" + path;
        std::ifstream probe(candidate);
        if (probe.good()) {
            return candidate;
        }
    }
    return path;
}

} // namespace

std::string WorkloadAdapter::resolvePath(const std::string& path) {
    return resolvePathLikeCli(path);
}

bool WorkloadAdapter::fileExists(const std::string& path) {
    std::ifstream probe(resolvePathLikeCli(path));
    return probe.good();
}

WorkloadAdapter::LoadResult WorkloadAdapter::fromFile(
    const std::string& file) const {
    LoadResult result;
    WorkloadParser parser(resolvePathLikeCli(file));
    result.workload = parser.parse();
    if (!parser.succeeded()) {
        const auto error = parser.error();
        result.failed = true;
        result.error = makeError(
            ErrorCategory::Workload, "workload_parse_failed",
            error.message, "workload.file", std::nullopt, "" /*scheduler*/,
            error.line != 0
                ? "line " + std::to_string(error.line)
                : "");
    }
    return result;
}

WorkloadAdapter::LoadResult WorkloadAdapter::fromTasks(
    const std::vector<TaskSpec>& tasks) const {
    LoadResult result;
    Workload workload;
    for (const TaskSpec& spec : tasks) {
        Task task(spec.id, spec.arrival, spec.priority, spec.deadline,
                  spec.period, spec.wcet);
        for (const PhaseSpec& phase : spec.phases) {
            task.addPhase(phase.type, phase.duration);
        }
        workload.addTask(std::move(task));
    }
    result.workload = std::move(workload);
    return result;
}

WorkloadAdapter::LoadResult WorkloadAdapter::resolve(
    const WorkloadSpec& spec) const {
    if (spec.file.has_value()) {
        return fromFile(*spec.file);
    }
    return fromTasks(spec.tasks);
}

} // namespace app
} // namespace ahs