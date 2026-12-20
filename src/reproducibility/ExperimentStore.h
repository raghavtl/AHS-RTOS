#pragma once
#include "ExperimentManifest.h"
#include "../application/ExperimentRequest.h"
#include "../application/ExperimentResult.h"
#include <string>
#include <optional>
#include <vector>

namespace ahs {
namespace reproducibility {

class ExperimentStore {
public:
    explicit ExperimentStore(std::string baseDir = "experiments");

    // Stores a complete experiment (request+result+manifest). Returns false with error on failure.
    // Generates identity/manifest internally if not provided.
    bool store(const ahs::app::ExperimentRequest& request,
               const ahs::app::ExperimentResult& result,
               const ExperimentIdentity& identity,
               const SoftwareIdentity& software,
               std::string& error) const;

    // Overload that builds identity/manifest automatically
    bool store(const ahs::app::ExperimentRequest& request,
               const ahs::app::ExperimentResult& result,
               std::string& error) const;

    // Stores a pre-built manifest (used for sequential vs deterministic id handling)
    enum class SaveStatus { Saved, IdInUse, Failed };
    SaveStatus storeManifest(const ExperimentManifest& manifest,
                             const std::string& requestJson,
                             const std::string& resultJson,
                             std::string& error) const;

    std::vector<std::string> listIds() const;
    bool recordPathExists(const std::string& experimentId) const;
    bool exists(const std::string& experimentId) const;
    std::optional<ExperimentManifest> loadManifest(const std::string& experimentId) const;
    std::optional<ahs::app::ExperimentRequest> loadRequest(const std::string& experimentId) const;
    std::optional<ahs::app::ExperimentResult> loadResult(const std::string& experimentId) const; // loads via manifest's result json if stored, else nullopt
    std::optional<std::string> loadResultJson(const std::string& experimentId) const;
    std::optional<std::string> loadRequestJson(const std::string& experimentId) const;
    std::optional<std::string> loadManifestJson(const std::string& experimentId) const;

    bool isCorrupted(const std::string& experimentId) const;
    bool isStale(const std::string& experimentId, std::string& details) const;

    std::string pathFor(const std::string& experimentId) const;
    const std::string& baseDir() const { return baseDir_; }

    static bool ensureDir(const std::string& path);
    static std::string readFileText(const std::string& path);
    static bool writeFileAtomic(const std::string& path, const std::string& content, std::string& error);

private:
    std::string baseDir_;
};

} // namespace reproducibility
} // namespace ahs
