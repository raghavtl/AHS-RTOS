#pragma once
#include "../application/ExperimentRequest.h"
#include "../workload/Workload.h"
#include <string>

namespace ahs {
namespace reproducibility {

// Deterministic canonicalization of experiment inputs.
// Equivalent configurations produce byte-identical strings irrespective of
// insertion order, map iteration order, or optional defaults.
// All floating-point values are formatted with maximum precision and no
// trailing zeros are removed (stable round-trip).
class ExperimentCanonical {
public:
    // Canonical string for an ExperimentRequest (includes workload tasks sorted by id,
    // scheduler normalized, coreCount, quantum, experimentName, description, metadata sorted).
    static std::string canonicalize(const ahs::app::ExperimentRequest& request,
                                    bool legacy = false);
    // Canonical string for a Workload (tasks sorted by id, phases in order but type normalized)
    static std::string canonicalize(const Workload& workload);
    // Canonical for a single TaskSpec (used internally)
    static std::string canonicalizeTask(const ahs::app::TaskSpec& task);
    // Helper: FNV-1a 64-bit hash hex of canonical string
    static std::string hash(const std::string& canonical);
    // Workload hash (deterministic, independent of file path)
    static std::string workloadHash(const ahs::app::ExperimentRequest& request);
    static std::string workloadHash(const Workload& workload);
};

} // namespace reproducibility
} // namespace ahs
