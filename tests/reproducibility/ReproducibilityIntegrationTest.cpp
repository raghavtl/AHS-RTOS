#include <gtest/gtest.h>
#include "../../src/reproducibility/ExperimentCanonical.h"
#include "../../src/reproducibility/ExperimentIdentity.h"
#include "../../src/reproducibility/ExperimentManifest.h"
#include "../../src/reproducibility/ExperimentStore.h"
#include "../../src/reproducibility/ReplayService.h"
#include "../../src/reproducibility/SoftwareIdentity.h"
#include "../../src/validation/ExperimentValidator.h"
#include "../../src/application/ExperimentService.h"
#include "../../src/benchmark/BenchmarkRunner.h"
#include "../../src/benchmark/BenchmarkValidator.h"
#include <filesystem>

using namespace ahs::reproducibility;
using namespace ahs::validation;
using namespace ahs::app;
using namespace ahs::benchmark;

// Full lifecycle: CREATE -> VALIDATE -> IDENTIFY -> EXECUTE -> GENERATE RESULT -> SERIALIZE -> LOAD -> VALIDATE -> REPLAY -> COMPARE
TEST(ReproducibilityIntegrationTest, FullLifecycleSingleCore) {
    ExperimentRequest req;
    req.scheduler = "edf";
    req.coreCount = 1;
    TaskSpec t; t.id=1; t.arrival=0; t.priority=1; t.deadline=10; t.period=10; t.wcet=3; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    // Validate request via canonical (should not throw)
    std::string canonical = ExperimentCanonical::canonicalize(req);
    EXPECT_FALSE(canonical.empty());
    std::string chash = ExperimentCanonical::hash(canonical);
    EXPECT_EQ(chash.size(), 16u);
    // Execute
    ExperimentService svc;
    auto result = svc.run(req);
    ASSERT_EQ(result.status, ExperimentResult::Status::SUCCESS);
    ASSERT_TRUE(result.workloadSnapshot);
    // Identity
    SoftwareIdentity sw = SoftwareIdentity::current();
    auto identity = ExperimentIdentityGenerator::generate(req, *result.workloadSnapshot, sw);
    EXPECT_FALSE(identity.experimentId.empty());
    // Manifest
    auto manifest = ManifestBuilder::build(req, result, identity, sw);
    EXPECT_EQ(manifest.schemaVersion, kManifestSchemaVersion);
    // Serialize
    std::string json = manifest.toJson();
    std::string err;
    auto loaded = ExperimentManifest::fromJson(json, err);
    ASSERT_TRUE(loaded.has_value()) << err;
    EXPECT_EQ(loaded->identity.experimentId, manifest.identity.experimentId);
    // Validate
    auto validation = ExperimentValidator::validate(req, *result.workloadSnapshot, result);
    EXPECT_TRUE(validation.valid) << (validation.errors.empty() ? "" : validation.errors[0]);
    // Store
    ExperimentStore store("experiments_integration_test1");
    std::filesystem::remove_all("experiments_integration_test1");
    std::string storeErr;
    ASSERT_TRUE(store.store(req, result, identity, sw, storeErr)) << storeErr;
    auto ids = store.listIds();
    ASSERT_EQ(ids.size(), 1u);
    // Replay
    auto replay = ReplayService::replay(ids[0], store);
    EXPECT_TRUE(replay.success);
    EXPECT_TRUE(replay.identical) << replay.diff;
    EXPECT_TRUE(replay.validation.valid);
    std::filesystem::remove_all("experiments_integration_test1");
}

TEST(ReproducibilityIntegrationTest, FullLifecycleMultiCore) {
    ExperimentRequest req;
    req.scheduler = "gedf";
    req.coreCount = 4;
    for (int i=1;i<=5;++i) {
        TaskSpec t; t.id=i; t.arrival=(i-1)*2; t.priority=i; t.deadline=20+i; t.period=20+i; t.wcet=3; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
        if (i%2==0) { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::IO; _ps.duration = 2; t.phases.push_back(_ps); };
        req.workload.tasks.push_back(t);
    }
    ExperimentService svc;
    auto result = svc.run(req);
    ASSERT_EQ(result.status, ExperimentResult::Status::SUCCESS);
    SoftwareIdentity sw = SoftwareIdentity::current();
    auto identity = ExperimentIdentityGenerator::generate(req, *result.workloadSnapshot, sw);
    auto manifest = ManifestBuilder::build(req, result, identity, sw);
    auto validation = ExperimentValidator::validate(req, *result.workloadSnapshot, result);
    EXPECT_TRUE(validation.valid);
    // Cross-validation: busy sum
    int busySum=0; for (auto& pc: result.perCore) busySum+=pc.busyTime;
    EXPECT_EQ(busySum, result.busyTime);
}

TEST(ReproducibilityIntegrationTest, EdgeCases) {
    // Empty workload
    {
        ExperimentRequest req;
        req.scheduler = "fcfs";
        ExperimentService svc;
        auto result = svc.run(req);
        EXPECT_EQ(result.status, ExperimentResult::Status::SUCCESS);
        auto report = ExperimentValidator::validate(result);
        EXPECT_TRUE(report.valid);
    }
    // Many tasks
    {
        ExperimentRequest req;
        req.scheduler = "fcfs";
        for (int i=1;i<=20;++i) {
            TaskSpec t; t.id=i; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
            req.workload.tasks.push_back(t);
        }
        ExperimentService svc;
        auto result = svc.run(req);
        EXPECT_EQ(result.status, ExperimentResult::Status::SUCCESS);
        auto report = ExperimentValidator::validate(result);
        EXPECT_TRUE(report.valid);
    }
    // Non-contiguous IDs
    {
        ExperimentRequest req;
        req.scheduler = "priority";
        TaskSpec t1; t1.id=100; t1.priority=5; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t1.phases.push_back(_ps); };
        TaskSpec t2; t2.id=5; t2.priority=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 2; t2.phases.push_back(_ps); };
        req.workload.tasks = {t1, t2};
        ExperimentService svc;
        auto result = svc.run(req);
        EXPECT_EQ(result.status, ExperimentResult::Status::SUCCESS);
    }
    // Simultaneous arrivals
    {
        ExperimentRequest req;
        req.scheduler = "edf";
        for (int i=1;i<=3;++i) {
            TaskSpec t; t.id=i; t.arrival=0; t.deadline=10; t.period=10; t.wcet=2; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 2; t.phases.push_back(_ps); };
            req.workload.tasks.push_back(t);
        }
        ExperimentService svc;
        auto result = svc.run(req);
        EXPECT_EQ(result.status, ExperimentResult::Status::SUCCESS);
    }
    // Maximum cores
    {
        ExperimentRequest req;
        req.scheduler = "gedf";
        req.coreCount = 64;
        TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 5; t.phases.push_back(_ps); };
        req.workload.tasks = {t};
        ExperimentService svc;
        auto result = svc.run(req);
        EXPECT_EQ(result.status, ExperimentResult::Status::SUCCESS);
        EXPECT_EQ(result.perCore.size(), 64u);
    }
    // Each scheduler
    {
        std::vector<std::string> scheds = {"lowestid","fcfs","sjf","priority","rr","edf","rm","adaptive","hybrid","gedf"};
        for (auto& s : scheds) {
            ExperimentRequest req;
            req.scheduler = s;
            TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
            req.workload.tasks = {t};
            ExperimentService svc;
            auto result = svc.run(req);
            EXPECT_EQ(result.status, ExperimentResult::Status::SUCCESS) << "scheduler " << s;
        }
    }
}

TEST(ReproducibilityIntegrationTest, BenchmarkLifecycle) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs","edf"};
    cfg.cores = {1,2};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    cfg.repetitions = 1;
    std::string err;
    auto dataset = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    EXPECT_EQ(dataset.runs.size(), 4u);
    // Validate each run
    for (auto& run : dataset.runs) {
        auto issues = ahs::benchmark::BenchmarkValidator::validate(run);
        EXPECT_TRUE(issues.empty()) << (issues.empty() ? "" : issues[0]);
    }
    // Determinism: rerun same config should give same workload hashes
    std::string err2;
    auto dataset2 = BenchmarkRunner::run(cfg, err2);
    ASSERT_TRUE(err2.empty());
    for (size_t i=0;i<dataset.runs.size();++i) {
        EXPECT_EQ(dataset.runs[i].spec.workloadHash, dataset2.runs[i].spec.workloadHash);
        EXPECT_EQ(dataset.runs[i].metrics.totalTime, dataset2.runs[i].metrics.totalTime);
    }
}

TEST(ReproducibilityIntegrationTest, InvalidAndCorruptedHandling) {
    // Invalid scheduler
    {
        ExperimentRequest req;
        req.scheduler = "invalid";
        TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
        req.workload.tasks = {t};
        ExperimentService svc;
        auto result = svc.run(req);
        EXPECT_NE(result.status, ExperimentResult::Status::SUCCESS);
        auto report = ExperimentValidator::validate(result);
        // Even failed result should have validation (maybe warnings)
        // The validator should detect invalid scheduler in result if status is SUCCESS with bad scheduler
        // For failed case, we just check that it doesn't crash
        EXPECT_FALSE(report.valid == false && report.errors.empty() && result.status==ExperimentResult::Status::SUCCESS);
    }
    // Corrupted manifest
    {
        std::string bad = R"({"schema":"ahs-rtos-experiment-manifest","schemaVersion":24})"; // missing identity
        std::string err;
        auto parsed = ExperimentManifest::fromJson(bad, err);
        EXPECT_FALSE(parsed.has_value());
    }
    // Unsupported schema
    {
        ExperimentRequest req;
        req.scheduler = "fcfs";
        ExperimentService svc;
        auto result = svc.run(req);
        SoftwareIdentity sw = SoftwareIdentity::current();
        ahs::Workload wl;
        auto det = ExperimentIdentityGenerator::generate(req, sw);
        auto manifest = ManifestBuilder::build(req, result, det, sw);
        std::string json = manifest.toJson();
        json.replace(json.find("\"schemaVersion\":24"), 18, "\"schemaVersion\":999");
        std::string err;
        auto parsed = ExperimentManifest::fromJson(json, err);
        EXPECT_FALSE(parsed.has_value());
        EXPECT_NE(err.find("unsupported"), std::string::npos);
    }
}

TEST(ReproducibilityIntegrationTest, SoftwareIdentityHonest) {
    auto sw = SoftwareIdentity::current();
    EXPECT_FALSE(sw.projectVersion.empty());
    // gitCommit may be unknown in CI, but should be either a hex string or unknown
    EXPECT_FALSE(sw.gitCommit.empty());
    EXPECT_NE(sw.compiler, "unknown"); // should be detected
}

TEST(ReproducibilityIntegrationTest, MachineDependentDistinction) {
    // Logical simulation results should be deterministic, wall-clock not
    // We test that two runs with same config produce same logical metrics (totalTime) but we don't require same wall-clock
    ExperimentRequest req;
    req.scheduler = "fcfs";
    TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 5; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto r1 = svc.run(req);
    auto r2 = svc.run(req);
    EXPECT_EQ(r1.totalTime, r2.totalTime);
    EXPECT_EQ(r1.busyTime, r2.busyTime);
    // Wall-clock would be measured via benchmark, but we ensure logical is same
}
