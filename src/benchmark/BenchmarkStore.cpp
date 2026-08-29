#include "BenchmarkStore.h"
#include "BenchmarkExporter.h"
#include "BenchmarkValidator.h"
#include "WorkloadGenerator.h"
#include "../api/ApiJson.h"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ahs {
namespace benchmark {

BenchmarkStore::BenchmarkStore(std::string baseDir) : baseDir_(std::move(baseDir)) {}

bool BenchmarkStore::ensureDir(const std::string& path) {
    try {
        std::filesystem::create_directories(path);
        return true;
    } catch (...) { return false; }
}

std::string BenchmarkStore::readFileText(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

std::string BenchmarkStore::pathFor(const std::string& benchmarkId) const {
    // Sanitize: disallow path traversal; only allow alphanumeric + - _
    std::string safe;
    for (char c : benchmarkId) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ) safe.push_back(c);
        else safe.push_back('_');
    }
    if (safe.empty()) safe = "unknown";
    return baseDir_ + "/" + safe;
}

bool BenchmarkStore::store(const BenchmarkDataset& dataset, std::string& error) const {
    std::string outDir = pathFor(dataset.benchmarkId);
    if (!ensureDir(outDir)) { error = "cannot create benchmark dir " + outDir; return false; }
    // Use exporter atomically (write to temp then rename would be ideal; exporter already overwrites atomically per file)
    if (!BenchmarkExporter::exportAll(dataset, outDir, error)) return false;
    // Also ensure baseDir listing is discoverable: no extra index needed, listIds scans filesystem.
    return true;
}

std::vector<std::string> BenchmarkStore::listIds() const {
    std::vector<std::string> ids;
    try {
        if (!std::filesystem::exists(baseDir_)) return ids;
        for (auto& entry : std::filesystem::directory_iterator(baseDir_)) {
            if (!entry.is_directory()) continue;
            std::string manifest = entry.path().string() + "/manifest.json";
            if (std::filesystem::exists(manifest)) {
                ids.push_back(entry.path().filename().string());
            }
        }
    } catch (...) {}
    return ids;
}

bool BenchmarkStore::exists(const std::string& benchmarkId) const {
    std::string p = pathFor(benchmarkId) + "/manifest.json";
    return std::filesystem::exists(p);
}

std::optional<std::string> BenchmarkStore::loadManifest(const std::string& benchmarkId) const {
    std::string p = pathFor(benchmarkId) + "/manifest.json";
    if (!std::filesystem::exists(p)) return std::nullopt;
    std::string text = readFileText(p);
    if (text.empty()) return std::nullopt;
    return text;
}

std::optional<std::string> BenchmarkStore::loadSummary(const std::string& benchmarkId) const {
    std::string p = pathFor(benchmarkId) + "/summary.json";
    if (!std::filesystem::exists(p)) return std::nullopt;
    std::string text = readFileText(p);
    if (text.empty()) return std::nullopt;
    return text;
}

std::optional<std::string> BenchmarkStore::loadRaw(const std::string& benchmarkId) const {
    std::string p = pathFor(benchmarkId) + "/raw_results.json";
    if (!std::filesystem::exists(p)) return std::nullopt;
    std::string text = readFileText(p);
    if (text.empty()) return std::nullopt;
    return text;
}

std::optional<std::string> BenchmarkStore::loadCsv(const std::string& benchmarkId) const {
    std::string p = pathFor(benchmarkId) + "/dataset.csv";
    if (!std::filesystem::exists(p)) return std::nullopt;
    std::string text = readFileText(p);
    if (text.empty()) return std::nullopt;
    return text;
}

bool BenchmarkStore::isCorrupted(const std::string& benchmarkId) const {
    auto manifest = loadManifest(benchmarkId);
    if (!manifest.has_value()) return true;
    ahs::api::JsonValue doc;
    ahs::api::JsonParseError err;
    if (!ahs::api::parseJson(*manifest, doc, err)) return true;
    if (!doc.isObject()) return true;
    if (doc.find("benchmarkId") == nullptr) return true;
    if (doc.find("config") == nullptr) return true;
    if (doc.find("summary") == nullptr) return true;
    if (!loadSummary(benchmarkId).has_value() ||
        !loadRaw(benchmarkId).has_value() ||
        !loadCsv(benchmarkId).has_value()) return true;
    return false;
}

bool BenchmarkStore::isStale(const std::string& benchmarkId, std::string& details) const {
    auto manifest = loadManifest(benchmarkId);
    if (!manifest.has_value()) { details = "manifest not found"; return true; }
    ahs::api::JsonValue doc;
    ahs::api::JsonParseError err;
    if (!ahs::api::parseJson(*manifest, doc, err)) { details = "manifest corrupted"; return true; }
    // Check runs array: each workloadHash must match regenerated hash for determinism
    const ahs::api::JsonValue* runs = doc.find("runs");
    if (runs && runs->isArray()) {
        for (const auto& entry : *runs->asArray()) {
            const ahs::api::JsonValue* profileVal = entry.find("profile");
            const ahs::api::JsonValue* seedVal = entry.find("seed");
            const ahs::api::JsonValue* hashVal = entry.find("workloadHash");
            const ahs::api::JsonValue* taskCountVal = entry.find("taskCount");
            if (!profileVal || !seedVal || !hashVal) {
                details = "run is missing profile, seed, or workload hash";
                return true;
            }
            const std::string* profile = profileVal->asString();
            auto seedOpt = seedVal->asInteger();
            const std::string* storedHash = hashVal->asString();
            if (!profile || !seedOpt.has_value() || !storedHash) {
                details = "run contains invalid replay metadata";
                return true;
            }
            int taskCount = 5;
            if (taskCountVal) {
                if (auto v = taskCountVal->asInteger()) taskCount = (int)*v;
            } else {
                // fallback to config taskCount
                if (auto* cfg = doc.find("config")) {
                    if (auto* tc = cfg->find("taskCount")) {
                        if (auto v = tc->asInteger()) taskCount = (int)*v;
                    }
                }
            }
            // Regenerate and compare
            if (!WorkloadGenerator::isValidProfile(*profile)) {
                details = "run contains an unknown workload profile";
                return true;
            }
            auto tasks = WorkloadGenerator::generateForProfile(*profile, taskCount, (int)*seedOpt);
            std::string text = WorkloadGenerator::toFileText(tasks);
            std::string regenHash = WorkloadGenerator::fileHash(text);
            if (regenHash != *storedHash) {
                details = "workload hash mismatch for profile " + *profile + " seed " + std::to_string(*seedOpt) + " (stored " + *storedHash + " vs regen " + regenHash + ")";
                return true;
            }
        }
    }
    // Also verify config canonical is present and non-empty
    const ahs::api::JsonValue* cfg = doc.find("config");
    if (cfg) {
        const ahs::api::JsonValue* canonical = cfg->find("canonical");
        if (canonical && canonical->asString() && canonical->asString()->empty()) {
            details = "empty canonical config";
            return true;
        }
    }
    details.clear();
    return false;
}

} // namespace benchmark
} // namespace ahs
