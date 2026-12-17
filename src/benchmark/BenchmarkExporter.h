#pragma once
#include "BenchmarkResult.h"
#include "BenchmarkConfig.h"
#include <string>

namespace ahs {
namespace benchmark {

class BenchmarkExporter {
public:
    // Ensure output dir exists
    static bool ensureDir(const std::string& path);
    // Export manifest.json
    static bool exportManifest(const BenchmarkDataset& dataset, const std::string& outDir, std::string& error);
    // Export raw/authoritative results (JSON lines + per-run JSON)
    static bool exportRaw(const BenchmarkDataset& dataset, const std::string& outDir, std::string& error);
    // Export summary JSON
    static bool exportSummary(const BenchmarkDataset& dataset, const std::string& outDir, std::string& error);
    // Export research-friendly CSV
    static bool exportCsv(const BenchmarkDataset& dataset, const std::string& outDir, std::string& error);
    // All exports
    static bool exportAll(const BenchmarkDataset& dataset, const std::string& outDir, std::string& error);
    // Helpers for manifest content
    static std::string buildManifestJson(const BenchmarkDataset& dataset);
    static std::string buildSummaryJson(const BenchmarkDataset& dataset);
    static std::string buildMetricsJson(const BenchmarkMetrics& metrics);
};

} // namespace benchmark
} // namespace ahs
