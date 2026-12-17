#include "ReplayService.h"
#include "SoftwareIdentity.h"
#include "ExperimentIdentity.h"
#include "../api/ApiJson.h"
#include "../application/adapters/ResultAdapter.h"
#include <sstream>

namespace ahs {
namespace reproducibility {

ReplayResult ReplayService::replay(const std::string& experimentId, const ExperimentStore& store) {
    auto manifestOpt = store.loadManifest(experimentId);
    if (!manifestOpt.has_value()) {
        ReplayResult r;
        r.error = "manifest not found for " + experimentId;
        r.validation.addError(r.error);
        return r;
    }
    return replay(*manifestOpt, store);
}

ReplayResult ReplayService::replay(const ExperimentManifest& manifest, const ExperimentStore& store) {
    ReplayResult result;
    result.originalResultHash = manifest.resultHash;
    const auto& experimentId = manifest.identity.experimentId;
    std::string staleDetails;
    if (store.isCorrupted(experimentId) || store.isStale(experimentId, staleDetails)) {
        result.error = "stored experiment failed integrity checks";
        if (!staleDetails.empty()) result.error += ": " + staleDetails;
        result.validation.addError(result.error);
        return result;
    }
    auto reqOpt = store.loadRequest(experimentId, true);
    if (!reqOpt.has_value()) {
        // Fallback: reconstruct from manifest's request field (which is limited)
        // Try to use manifest.request directly
        // If store's request.json missing, use manifest.request
        // For now, error
        result.error = "request not found for " + manifest.identity.experimentId;
        result.validation.addError(result.error);
        return result;
    }
    ahs::app::ExperimentRequest request = *reqOpt;
    // Preserve original experimentId in metadata for traceability? Not needed.
    ahs::app::ExperimentService service;
    ahs::app::ExperimentResult replayed = service.run(request);
    result.replayedResult = replayed;
    result.success = replayed.status == ahs::app::ExperimentResult::Status::SUCCESS &&
                     replayed.executed && replayed.allCompleted;
    if (!result.success) result.error = "replay did not complete an execution";
    SoftwareIdentity sw = SoftwareIdentity::current();
    ExperimentIdentity newId;
    if (replayed.workloadSnapshot) {
        newId = ExperimentIdentityGenerator::generate(request, *replayed.workloadSnapshot, sw);
    } else {
        newId = ExperimentIdentityGenerator::generate(request, sw);
    }
    ExperimentManifest replayedManifest = ManifestBuilder::build(request, replayed, newId, sw);
    result.replayedManifest = replayedManifest;

    // Validation of replayed result
    if (replayed.workloadSnapshot) {
        result.validation = ahs::validation::ExperimentValidator::validate(request, *replayed.workloadSnapshot, replayed);
    } else {
        result.validation = ahs::validation::ExperimentValidator::validate(replayed);
    }
    if (!result.success) result.validation.addError(result.error);

    // Compare resultHash and key metrics
    std::string origHash = manifest.resultHash;
    std::string newHash = replayedManifest.resultHash;
    // For deterministic experiments, resultHash should match. For workloads with same config, it will.
    // Also compare completions, totalTime etc. directly
    bool hashMatch = (origHash == newHash);
    bool completionsMatch = (manifest.completions == replayed.completions);
    bool timeMatch = (manifest.totalTime == replayed.totalTime && manifest.busyTime == replayed.busyTime);
    bool documentMatch = true;
    if (!manifest.resultDocumentHash.empty()) {
        auto stored = store.loadResultJson(experimentId);
        ahs::api::JsonValue original, fresh;
        ahs::api::JsonParseError parseError;
        std::ostringstream output;
        documentMatch = stored && ahs::api::parseJson(*stored, original, parseError) &&
            ahs::app::ResultAdapter{}.writePhase18Json(replayed, output, experimentId) &&
            ahs::api::parseJson(output.str(), fresh, parseError);
        if (documentMatch) {
            // Replaying a file snapshot uses inline input. Keep the source label from the original.
            if (const auto* source = original.find("workload_source")) fresh.put("workload_source", *source);
            documentMatch = fresh.serialize() == original.serialize();
        }
        result.orderedTraceVerified = documentMatch;
    }
    result.identical = result.success && manifest.executed && documentMatch && hashMatch &&
                       completionsMatch && timeMatch && result.validation.valid;

    if (!result.identical) {
        std::ostringstream diff;
        if (!hashMatch) diff << "resultHash mismatch: " << origHash << " vs " << newHash << "; ";
        if (!completionsMatch) diff << "completions differ; ";
        if (!timeMatch) diff << "totalTime/busy differ: " << manifest.totalTime << "/" << manifest.busyTime << " vs " << replayed.totalTime << "/" << replayed.busyTime << "; ";
        if (!documentMatch) diff << "canonical result or ordered trace differs; ";
        if (!result.validation.valid) {
            diff << "validation errors: ";
            for (auto& e : result.validation.errors) diff << e << "; ";
        }
        result.diff = diff.str();
        if (result.diff.empty()) result.diff = "replay differs from original";
    }

    return result;
}

bool ReplayService::isIdentical(const ExperimentManifest& a, const ExperimentManifest& b) {
    return a.resultHash == b.resultHash && a.completions == b.completions && a.totalTime == b.totalTime;
}

} // namespace reproducibility
} // namespace ahs
