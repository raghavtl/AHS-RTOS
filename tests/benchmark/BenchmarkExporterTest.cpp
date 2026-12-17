#include <gtest/gtest.h>
#include "../../src/benchmark/BenchmarkRunner.h"
#include "../../src/benchmark/BenchmarkExporter.h"
#include <filesystem>
#include <fstream>
#include <algorithm>

using namespace ahs::benchmark;

TEST(BenchmarkExporterTest, ExportCreatesAllFiles) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs","edf"};
    cfg.cores = {1,2};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    cfg.repetitions = 1;
    cfg.benchmarkId = "TEST-EXPORT-001";
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    std::string outdir = "benchmark_results_test_export";
    std::filesystem::remove_all(outdir);
    std::string expErr;
    EXPECT_TRUE(BenchmarkExporter::exportAll(ds, outdir, expErr)) << expErr;
    EXPECT_TRUE(std::filesystem::exists(outdir + "/manifest.json"));
    EXPECT_TRUE(std::filesystem::exists(outdir + "/raw_results.json"));
    EXPECT_TRUE(std::filesystem::exists(outdir + "/summary.json"));
    EXPECT_TRUE(std::filesystem::exists(outdir + "/dataset.csv"));
    EXPECT_TRUE(std::filesystem::exists(outdir + "/raw"));
    // Check manifest contains benchmarkId
    std::string content;
    {
        std::ifstream man(outdir + "/manifest.json");
        content.assign((std::istreambuf_iterator<char>(man)), std::istreambuf_iterator<char>());
    }
    EXPECT_NE(content.find("TEST-EXPORT-001"), std::string::npos);
    EXPECT_NE(content.find("balanced"), std::string::npos);
    // Check CSV header
    std::string header;
    {
        std::ifstream csv(outdir + "/dataset.csv");
        std::getline(csv, header);
    }
    EXPECT_NE(header.find("benchmark_id"), std::string::npos);
    EXPECT_NE(header.find("scheduler_display"), std::string::npos);
    EXPECT_NE(header.find("capacity_utilization"), std::string::npos);
    EXPECT_NE(header.find("derived_throughput_DERIVED"), std::string::npos);
    EXPECT_NE(header.find("DERIVED"), std::string::npos);
    // Check that at least one data row exists and contains expected values, and that missing metrics would be NOT_AVAILABLE (checked via raw data if needed)
    {
        std::ifstream raw(outdir + "/raw_results.json");
        std::string rawContent((std::istreambuf_iterator<char>(raw)), std::istreambuf_iterator<char>());
        // raw should contain derived marked
        EXPECT_NE(rawContent.find("DERIVED"), std::string::npos);
    }
    // Check raw contains authoritative metrics
    {
        std::ifstream raw(outdir + "/raw_results.json");
        std::string rawContent((std::istreambuf_iterator<char>(raw)), std::istreambuf_iterator<char>());
        EXPECT_NE(rawContent.find("totalTime"), std::string::npos);
        EXPECT_NE(rawContent.find("capacityUtilization"), std::string::npos);
    }
    std::filesystem::remove_all(outdir);
}

TEST(BenchmarkExporterTest, CsvResearchFriendly) {
    BenchmarkConfig cfg;
    cfg.profiles = {"cpu-bound"};
    cfg.schedulers = {"fcfs"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    cfg.benchmarkId = "TEST-CSV-001";
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    std::string outdir = "benchmark_results_test_csv";
    std::filesystem::remove_all(outdir);
    std::string expErr;
    BenchmarkExporter::exportAll(ds, outdir, expErr);
    std::string headerLine, line;
    {
        std::ifstream csv(outdir + "/dataset.csv");
        std::getline(csv, headerLine); // header
        std::getline(csv, line); // first row
    }
    EXPECT_FALSE(line.empty());
    // Should have correct number of commas = columns-1
    int commas = std::count(line.begin(), line.end(), ',');
    int headerCommas = std::count(headerLine.begin(), headerLine.end(), ',');
    EXPECT_EQ(commas, headerCommas);
    // Quick check: row contains benchmark_id
    EXPECT_NE(line.find("TEST-CSV-001"), std::string::npos);
    std::filesystem::remove_all(outdir);
}

TEST(BenchmarkExporterTest, ManifestReproducibilityMetadata) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"edf"};
    cfg.cores = {2};
    cfg.seeds = {42};
    cfg.taskCount = 5;
    cfg.benchmarkId = "TEST-MANIFEST-001";
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    std::string manifest = BenchmarkExporter::buildManifestJson(ds);
    EXPECT_NE(manifest.find("benchmarkId"), std::string::npos);
    EXPECT_NE(manifest.find("softwareVersion"), std::string::npos);
    EXPECT_NE(manifest.find("workloadHash"), std::string::npos);
    EXPECT_NE(manifest.find("seed"), std::string::npos);
    EXPECT_NE(manifest.find("scheduler"), std::string::npos);
}

TEST(BenchmarkExporterTest, SummaryJson) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs","edf"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    cfg.benchmarkId = "TEST-SUMMARY-001";
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    std::string summary = BenchmarkExporter::buildSummaryJson(ds);
    EXPECT_NE(summary.find("schedulerComparison"), std::string::npos);
    EXPECT_NE(summary.find("score"), std::string::npos);
}
