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
        return r;
    }
    return replay(*manifestOpt, store);
}

ReplayResult ReplayService::replay(const ExperimentManifest& manifest, const ExperimentStore& store) {
    ReplayResult result;
    auto reqOpt = store.loadRequest(manifest.identity.experimentId);
    if (!reqOpt.has_value()) {
        // Fallback: reconstruct from manifest's request field (which is limited)
        // Try to use manifest.request directly
        // If store's request.json missing, use manifest.request
        // For now, error
        result.error = "request not found for " + manifest.identity.experimentId;
        return result;
    }
    ahs::app::ExperimentRequest request = *reqOpt;
    // Preserve original experimentId in metadata for traceability? Not needed.
    ahs::app::ExperimentService service;
    ahs::app::ExperimentResult replayed = service.run(request);
    result.replayedResult = replayed;
    result.success = (replayed.status == ahs::app::ExperimentResult::Status::SUCCESS);
    if (replayed.status != ahs::app::ExperimentResult::Status::SUCCESS) {
        result.error = "replayed experiment failed with status";
        // Still try to compare?
    }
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

    // Compare resultHash and key metrics
    std::string origHash = manifest.resultHash;
    std::string newHash = replayedManifest.resultHash;
    // For deterministic experiments, resultHash should match. For workloads with same config, it will.
    // Also compare completions, totalTime etc. directly
    bool hashMatch = (origHash == newHash);
    bool completionsMatch = (manifest.completions == replayed.completions);
    bool timeMatch = (manifest.totalTime == replayed.totalTime && manifest.busyTime == replayed.busyTime);
    // Summary hashes alone cannot distinguish two timelines with identical
    // completion and core totals. Compare recorded events in engine order.
    bool traceMatch = false;
    const auto stored = store.loadResultJson(manifest.identity.experimentId);
    std::ostringstream replayJson;
    ahs::api::JsonValue originalDoc, replayDoc;
    ahs::api::JsonParseError parseError;
    if (stored && ahs::app::ResultAdapter{}.writePhase18Json(replayed, replayJson) &&
        ahs::api::parseJson(*stored, originalDoc, parseError) &&
        ahs::api::parseJson(replayJson.str(), replayDoc, parseError)) {
        const auto* originalExec = originalDoc.find("execution");
        const auto* replayExec = replayDoc.find("execution");
        const auto* originalEvents = originalExec ? originalExec->find("events") : nullptr;
        const auto* replayEvents = replayExec ? replayExec->find("events") : nullptr;
        traceMatch = (!originalEvents && !replayEvents && !manifest.executed) ||
            (originalEvents && replayEvents && originalEvents->serialize() == replayEvents->serialize());
    }
    result.identical = result.success && hashMatch && completionsMatch && timeMatch &&
        traceMatch && result.validation.valid;

    if (!result.identical) {
        std::ostringstream diff;
        if (!hashMatch) diff << "resultHash mismatch: " << origHash << " vs " << newHash << "; ";
        if (!completionsMatch) diff << "completions differ; ";
        if (!timeMatch) diff << "totalTime/busy differ: " << manifest.totalTime << "/" << manifest.busyTime << " vs " << replayed.totalTime << "/" << replayed.busyTime << "; ";
        if (!traceMatch) diff << "recorded execution trace differs or is unavailable; ";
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
