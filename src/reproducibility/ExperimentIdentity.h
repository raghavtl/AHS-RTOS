#pragma once
#include "SoftwareIdentity.h"
#include "ExperimentCanonical.h"
#include "../application/ExperimentRequest.h"
#include "../workload/Workload.h"
#include <string>
#include <optional>

namespace ahs {
namespace reproducibility {

struct ExperimentIdentity {
    std::string experimentId; // e.g., EXP-ABCD1234 (hash-based, deterministic)
    std::string configHash;   // hash of canonical ExperimentRequest
    std::string workloadHash; // hash of canonical Workload
    std::string fullHash;     // hash of canonical + workloadHash + software canonical (without timestamp)
    std::string canonicalConfig; // for audit
};

class ExperimentIdentityGenerator {
public:
    // Deterministic identity from request + resolved workload. No timestamps, no random.
    static ExperimentIdentity generate(const ahs::app::ExperimentRequest& request,
                                       const Workload& workload,
                                       const SoftwareIdentity& software);
    static ExperimentIdentity generate(const ahs::app::ExperimentRequest& request,
                                       const SoftwareIdentity& software);
    // Helper: makes EXP-XXXX from hash (first 8 chars)
    static std::string makeExperimentId(const std::string& fullHash);
};

} // namespace reproducibility
} // namespace ahs
