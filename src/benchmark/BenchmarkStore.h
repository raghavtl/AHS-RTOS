#pragma once
#include "BenchmarkResult.h"
#include "BenchmarkConfig.h"
#include <string>
#include <vector>
#include <optional>

namespace ahs {
namespace benchmark {

class BenchmarkStore {
public:
    // Base directory for persisted benchmarks (default "benchmark_results")
    explicit BenchmarkStore(std::string baseDir = "benchmark_results");

    // Persist a fully executed dataset; returns true on success, false with error
    bool store(const BenchmarkDataset& dataset, std::string& error) const;

    // List stored benchmark ids (directory names that contain manifest.json)
    std::vector<std::string> listIds() const;

    // Load manifest json text for id; nullopt when not found or corrupted
    std::optional<std::string> loadManifest(const std::string& benchmarkId) const;

    // Load summary json text
    std::optional<std::string> loadSummary(const std::string& benchmarkId) const;

    // Load raw results json text
    std::optional<std::string> loadRaw(const std::string& benchmarkId) const;

    // Load dataset csv text
    std::optional<std::string> loadCsv(const std::string& benchmarkId) const;

    // Check existence
    bool exists(const std::string& benchmarkId) const;

    // Corruption detection: manifest exists but fails json parse or missing required keys
    bool isCorrupted(const std::string& benchmarkId) const;

    // Stale detection: stored config hash != regenerated hash (canonical string)
    bool isStale(const std::string& benchmarkId, std::string& details) const;

    // Resolve filesystem path for id
    std::string pathFor(const std::string& benchmarkId) const;

    // Base directory accessor
    const std::string& baseDir() const { return baseDir_; }

    // Atomic helpers
    static bool ensureDir(const std::string& path);
    static std::string readFileText(const std::string& path);

private:
    std::string baseDir_;
};

} // namespace benchmark
} // namespace ahs
