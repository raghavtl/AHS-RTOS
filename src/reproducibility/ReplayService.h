#pragma once
#include "ExperimentManifest.h"
#include "ExperimentStore.h"
#include "../application/ExperimentService.h"
#include "../validation/ExperimentValidator.h"
#include <string>

namespace ahs {
namespace reproducibility {

struct ReplayResult {
    bool success = false; // replay executed without crash
    bool identical = false; // resultHash matches manifest's resultHash and validation passes
    bool orderedTraceVerified = false;
    std::string originalResultHash;
    std::string diff; // human readable diff if not identical
    ahs::app::ExperimentResult replayedResult;
    ExperimentManifest replayedManifest;
    ahs::validation::ValidationReport validation;
    std::string error; // if success false
};

class ReplayService {
public:
    // Replays a stored experiment by its id, using the same real execution path.
    // Returns comparison between original manifest and replayed result.
    static ReplayResult replay(const std::string& experimentId, const ExperimentStore& store);
    static ReplayResult replay(const ExperimentManifest& manifest, const ExperimentStore& store);
    // Helper to compare two manifests/results for identity
    static bool isIdentical(const ExperimentManifest& original, const ExperimentManifest& replayed);
};

} // namespace reproducibility
} // namespace ahs
