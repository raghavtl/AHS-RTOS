#include "ExperimentIdentity.h"
#include <sstream>

namespace ahs {
namespace reproducibility {

std::string ExperimentIdentityGenerator::makeExperimentId(const std::string& fullHash) {
    // Use first 8 hex chars for human readable, prefixed with EXP-
    std::string shortHash = fullHash.substr(0, 8);
    for (char& c : shortHash) c = toupper(c);
    return "EXP-" + shortHash;
}

ExperimentIdentity ExperimentIdentityGenerator::generate(const ahs::app::ExperimentRequest& request,
                                                         const Workload& workload,
                                                         const SoftwareIdentity& software) {
    std::string canonicalReq = ExperimentCanonical::canonicalize(request);
    std::string canonicalWorkload = ExperimentCanonical::canonicalize(workload);
    std::string configHash = ExperimentCanonical::hash(canonicalReq);
    std::string workloadHash = ExperimentCanonical::hash(canonicalWorkload);
    // Full hash includes software canonical (without timestamp) for traceability but not for identity stability across builds?
    // For deterministic identity across machines, we exclude software timestamp but include version+commit.
    std::string combined = canonicalReq + "|workloadHash=" + workloadHash + "|software=" + software.canonicalString();
    std::string fullHash = ExperimentCanonical::hash(combined);
    ExperimentIdentity id;
    id.experimentId = makeExperimentId(fullHash);
    id.configHash = configHash;
    id.workloadHash = workloadHash;
    id.fullHash = fullHash;
    id.canonicalConfig = canonicalReq;
    return id;
}

ExperimentIdentity ExperimentIdentityGenerator::generate(const ahs::app::ExperimentRequest& request,
                                                         const SoftwareIdentity& software) {
    std::string canonicalReq = ExperimentCanonical::canonicalize(request);
    std::string workloadHash = ExperimentCanonical::workloadHash(request);
    std::string configHash = ExperimentCanonical::hash(canonicalReq);
    std::string combined = canonicalReq + "|workloadHash=" + workloadHash + "|software=" + software.canonicalString();
    std::string fullHash = ExperimentCanonical::hash(combined);
    ExperimentIdentity id;
    id.experimentId = makeExperimentId(fullHash);
    id.configHash = configHash;
    id.workloadHash = workloadHash;
    id.fullHash = fullHash;
    id.canonicalConfig = canonicalReq;
    return id;
}

} // namespace reproducibility
} // namespace ahs
