#pragma once

#include <string>

#include "../../workload/Workload.h"
#include "../ExperimentRequest.h"
#include "../ExperimentErrors.h"

namespace ahs {
namespace app {

/*
 * Phase 19 workload boundary.
 *
 * Translates the caller-facing workload specification (file or inline task
 * listing) into the existing verified engine Workload. The engine Task and
 * Workload types remain internal to the adapter boundary.
 */
class WorkloadAdapter {
public:
    /*
     * Result of a translation attempt. When `failed` is true, `error` holds
     * a structured Workload error and `workload` is the empty workload.
     */
    struct LoadResult {
        bool failed = false;
        ExperimentError error;
        Workload workload;
    };

    // Loads a workload file (WorkloadParser). `file` is resolved against
    // the working directory and, on failure, against the repository source
    // directory exactly like the existing CLI path resolution.
    [[nodiscard]] LoadResult fromFile(const std::string& file) const;

    // Builds a workload from an inline task listing. Every task field is
    // preserved into the engine model. An empty listing yields an explicit
    // empty workload (never a substituted default).
    [[nodiscard]] LoadResult fromTasks(const std::vector<TaskSpec>& tasks) const;

    // Resolves the given workload spec: file when present, inline listing
    // otherwise (both present is rejected by validation beforehand).
    [[nodiscard]] LoadResult resolve(const WorkloadSpec& spec) const;

    // Resolves a workload path exactly like the existing CLI: as given,
    // then next to the executable (Windows), then against the repository
    // source directory when the build defines AHS_RTOS_SOURCE_DIR.
    [[nodiscard]] static std::string resolvePath(const std::string& path);

    // True when `path` refers to an existing readable file (after the same
    // resolution as fromFile). Used by the validator for early rejection.
    [[nodiscard]] static bool fileExists(const std::string& path);
};

} // namespace app
} // namespace ahs