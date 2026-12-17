#pragma once
#include "SoftwareIdentity.h"
#include "ExperimentIdentity.h"
#include "../application/ExperimentRequest.h"
#include "../application/ExperimentResult.h"
#include <string>
#include <optional>
#include <vector>

namespace ahs {
namespace reproducibility {

// Schema version for persisted manifests. Bump on breaking change; loader rejects unknown.
constexpr int kManifestSchemaVersion = 24;

struct ExperimentManifest {
    int schemaVersion = kManifestSchemaVersion;
    std::string schema = "ahs-rtos-experiment-manifest";
    ExperimentIdentity identity;
    SoftwareIdentity software;
    std::string createdAt; // ISO8601

    // Configuration snapshot (deterministic)
    ahs::app::ExperimentRequest request;
    std::string canonicalRequest;
    std::string workloadHash;

    // Execution summary (from ExperimentResult)
    bool executed = false;
    int totalTime = 0;
    int busyTime = 0;
    int idleTime = 0;
    double capacityUtilization = 0.0;
    std::map<int,int> completions;
    int missedDeadlines = 0;
    std::string scheduler;
    std::size_t coreCount = 1;

    // Validation
    bool validated = false;
    std::vector<std::string> validationErrors;

    // Result hash (hash of canonical result JSON)
    std::string resultHash;
    // Optional for legacy records. Covers the complete stored JSON, including events.
    std::string resultDocumentHash;

    // For benchmark-derived experiments
    std::optional<std::string> benchmarkId;
    std::optional<int> seed;
    std::optional<int> repetition;

    // Serialization helpers
    std::string toJson() const;
    static std::optional<ExperimentManifest> fromJson(const std::string& json, std::string& error);
    static std::optional<ExperimentManifest> fromJson(const std::string& json); // overload without error details
};

class ManifestBuilder {
public:
    static ExperimentManifest build(const ahs::app::ExperimentRequest& request,
                                    const ahs::app::ExperimentResult& result,
                                    const ExperimentIdentity& identity,
                                    const SoftwareIdentity& software);
    static std::string computeResultHash(const ahs::app::ExperimentResult& result);
};

} // namespace reproducibility
} // namespace ahs
