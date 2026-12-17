#include "../ProcessCapture.h"
#include <gtest/gtest.h>
#include <cstdio>
#include <string>
#include <filesystem>
#include <fstream>

#ifndef AHS_CTL_BINARY
#error "AHS_CTL_BINARY must be defined"
#endif

static std::string runCtl(const std::string& args) {
    std::string cmd = ahs::test::executableCommand(AHS_CTL_BINARY) + " " + args + " 2>&1";
    std::string output;
    FILE* pipe = ahs::test::openCommand(cmd);
    if (!pipe) return "";
    char buf[4096];
    while (fgets(buf, sizeof(buf), pipe)) output += buf;
    ahs::test::closeCommand(pipe);
    return output;
}

TEST(BenchmarkCliTest, ProfilesListsAll) {
    std::string out = runCtl("benchmark profiles");
    EXPECT_NE(out.find("cpu-bound"), std::string::npos);
    EXPECT_NE(out.find("io-bound"), std::string::npos);
    EXPECT_NE(out.find("balanced"), std::string::npos);
    EXPECT_NE(out.find("deadline-sensitive"), std::string::npos);
    EXPECT_NE(out.find("mixed"), std::string::npos);
    // Should not expose phase13 etc
    EXPECT_EQ(out.find("phase13"), std::string::npos);
    EXPECT_EQ(out.find("phase14"), std::string::npos);
}

TEST(BenchmarkCliTest, GenerateCreatesFile) {
    std::string tmp = "benchmark_cli_test_workload.txt";
    std::filesystem::remove(tmp);
    std::string out = runCtl("benchmark generate --profile balanced --tasks 3 --seed 42 --output " + tmp);
    EXPECT_NE(out.find("Generated"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(tmp));
    std::string content;
    {
        std::ifstream in(tmp);
        content.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    EXPECT_NE(content.find("TASK 1"), std::string::npos);
    EXPECT_NE(content.find("arrival="), std::string::npos);
    std::filesystem::remove(tmp);
}

TEST(BenchmarkCliTest, GenerateDeterministic) {
    std::string tmp1 = "benchmark_cli_test_det1.txt";
    std::string tmp2 = "benchmark_cli_test_det2.txt";
    std::filesystem::remove(tmp1);
    std::filesystem::remove(tmp2);
    runCtl("benchmark generate --profile cpu-bound --tasks 5 --seed 99 --output " + tmp1);
    runCtl("benchmark generate --profile cpu-bound --tasks 5 --seed 99 --output " + tmp2);
    std::string sa, sb;
    {
        std::ifstream a(tmp1);
        sa.assign((std::istreambuf_iterator<char>(a)), std::istreambuf_iterator<char>());
    }
    {
        std::ifstream b(tmp2);
        sb.assign((std::istreambuf_iterator<char>(b)), std::istreambuf_iterator<char>());
    }
    EXPECT_EQ(sa, sb);
    std::filesystem::remove(tmp1);
    std::filesystem::remove(tmp2);
}

TEST(BenchmarkCliTest, RunProducesManifestAndCsv) {
    std::string outdir = "benchmark_cli_test_output";
    std::filesystem::remove_all(outdir);
    std::string cmd = "benchmark run --profile balanced --schedulers fcfs,edf --cores 1,2 --seeds 42 --reps 1 --tasks 3 --output " + outdir;
    std::string out = runCtl(cmd);
    EXPECT_NE(out.find("BENCHMARK RUN"), std::string::npos);
    EXPECT_NE(out.find("RAW METRICS"), std::string::npos);
    EXPECT_NE(out.find("SCHEDULER COMPARISON"), std::string::npos);
    EXPECT_NE(out.find("VALIDATION"), std::string::npos);
    EXPECT_NE(out.find("FRESH-RUN DETERMINISM"), std::string::npos);
    EXPECT_NE(out.find("EXPORT"), std::string::npos);
    // Check files exist
    bool foundManifest=false;
    for (auto& e : std::filesystem::directory_iterator(outdir)) {
        if (e.is_directory()) {
            if (std::filesystem::exists(e.path().string()+"/manifest.json")) foundManifest=true;
        }
    }
    EXPECT_TRUE(foundManifest) << out;
    // CSV should exist inside subdir
    bool foundCsv=false;
    for (auto& e: std::filesystem::recursive_directory_iterator(outdir)) {
        if (e.path().filename()=="dataset.csv") foundCsv=true;
    }
    EXPECT_TRUE(foundCsv);
    // Check not exposing phase identifiers in new output? Should use G-EDF not phase17
    // Since we used fcfs/edf, ensure output contains FCFS/EDF not phase
    EXPECT_NE(out.find("FCFS"), std::string::npos);
    std::filesystem::remove_all(outdir);
}

TEST(BenchmarkCliTest, RunOutputHasNoPlaceholderText) {
    std::string outdir = "benchmark_cli_check";
    std::filesystem::remove_all(outdir);
    std::string out = runCtl("benchmark run --profile balanced --schedulers edf --cores 1 --seeds 42 --reps 1 --tasks 3 --output " + outdir);
    EXPECT_EQ(out.find("placeholder"), std::string::npos);
    EXPECT_EQ(out.find("seeds []"), std::string::npos);
    EXPECT_EQ(out.find("benchmarkId=;"), std::string::npos);
    EXPECT_EQ(out.find("93%5"), std::string::npos);
    EXPECT_EQ(out.find("Rate Monotonic1"), std::string::npos);
    EXPECT_EQ(out.find("valuesare"), std::string::npos);
    std::filesystem::remove_all(outdir);
}

TEST(BenchmarkCliTest, CpuBoundMetadataIsNotRealTime) {
    std::string out = runCtl("benchmark generate --profile cpu-bound --tasks 4 --seed 42 --output benchmark_cli_cpu_metadata.txt");
    EXPECT_NE(out.find("Real-Time         : NO"), std::string::npos);
    EXPECT_NE(out.find("Periodic          : NO"), std::string::npos);
    std::filesystem::remove("benchmark_cli_cpu_metadata.txt");
}

TEST(BenchmarkCliTest, LocalReplayVerifiesFreshRunDeterminism) {
    std::string out = runCtl("benchmark replay --profile balanced --scheduler edf --cores 2 --seed 42");
    EXPECT_NE(out.find("BENCHMARK DETERMINISM"), std::string::npos);
    EXPECT_NE(out.find("FRESH-RUN DETERMINISM"), std::string::npos);
    EXPECT_NE(out.find("Overall            : PASS"), std::string::npos);
}

TEST(BenchmarkCliTest, InvalidProfileRejected) {
    std::string out = runCtl("benchmark generate --profile unknown123 --tasks 3 --seed 42 --output tmp.txt");
    EXPECT_NE(out.find("Unknown profile"), std::string::npos);
}

TEST(BenchmarkCliTest, InvalidConfigRejected) {
    std::string out = runCtl("benchmark run --profile balanced --tasks 0 --output benchmark_cli_test_invalid");
    EXPECT_NE(out.find("Invalid benchmark config"), std::string::npos);
}
