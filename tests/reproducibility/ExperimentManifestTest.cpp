#include <gtest/gtest.h>
#include "../../src/reproducibility/ExperimentManifest.h"
#include "../../src/reproducibility/SoftwareIdentity.h"
#include "../../src/application/ExperimentService.h"

using namespace ahs::reproducibility;
using namespace ahs::app;

TEST(ExperimentManifestTest, BuildAndSerialize) {
    ExperimentRequest req;
    req.scheduler = "edf";
    req.coreCount = 2;
    TaskSpec t; t.id=1; t.arrival=0; t.priority=1; t.deadline=10; t.period=10; t.wcet=3; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    ASSERT_EQ(result.status, ExperimentResult::Status::SUCCESS);
    ASSERT_TRUE(result.workloadSnapshot);
    SoftwareIdentity sw = SoftwareIdentity::current();
    auto det = ExperimentIdentityGenerator::generate(req, *result.workloadSnapshot, sw);
    auto manifest = ManifestBuilder::build(req, result, det, sw);
    EXPECT_EQ(manifest.schemaVersion, kManifestSchemaVersion);
    EXPECT_FALSE(manifest.identity.experimentId.empty());
    EXPECT_FALSE(manifest.workloadHash.empty());
    EXPECT_FALSE(manifest.resultHash.empty());
    std::string json = manifest.toJson();
    EXPECT_NE(json.find("experimentId"), std::string::npos);
    EXPECT_NE(json.find("workloadHash"), std::string::npos);
    // Roundtrip
    std::string err;
    auto parsed = ExperimentManifest::fromJson(json, err);
    ASSERT_TRUE(parsed.has_value()) << err;
    EXPECT_EQ(parsed->identity.experimentId, manifest.identity.experimentId);
    EXPECT_EQ(parsed->workloadHash, manifest.workloadHash);
}

TEST(ExperimentManifestTest, SchemaVersionRejected) {
    ExperimentRequest req;
    req.scheduler = "fcfs";
    ExperimentService svc;
    auto result = svc.run(req);
    SoftwareIdentity sw = SoftwareIdentity::current();
    ahs::Workload wl;
    auto det = ExperimentIdentityGenerator::generate(req, sw);
    auto manifest = ManifestBuilder::build(req, result, det, sw);
    std::string json = manifest.toJson();
    // Tamper version
    std::string bad = json;
    size_t pos = bad.find("\"schemaVersion\":24");
    ASSERT_NE(pos, std::string::npos);
    bad.replace(pos, 18, "\"schemaVersion\":999");
    std::string err;
    auto parsed = ExperimentManifest::fromJson(bad, err);
    EXPECT_FALSE(parsed.has_value());
    EXPECT_NE(err.find("unsupported"), std::string::npos);
}

TEST(ExperimentManifestTest, MissingIdentityRejected) {
    std::string bad = R"({"schema":"ahs-rtos-experiment-manifest","schemaVersion":24})";
    std::string err;
    auto parsed = ExperimentManifest::fromJson(bad, err);
    EXPECT_FALSE(parsed.has_value());
}

TEST(ExperimentManifestTest, ResultHashIsDeterministic) {
    ExperimentRequest req;
    req.scheduler = "fcfs";
    TaskSpec t; t.id=1; t.arrival=0; t.priority=1; t.deadline=10; t.period=10; t.wcet=5; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 5; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto r1 = svc.run(req);
    auto r2 = svc.run(req);
    SoftwareIdentity sw = SoftwareIdentity::current();
    ahs::Workload wl;
    ahs::Task task(1,0,1); task.addPhase(ahs::PhaseType::CPU, 5); wl.addTask(task);
    auto det = ExperimentIdentityGenerator::generate(req, wl, sw);
    auto m1 = ManifestBuilder::build(req, r1, det, sw);
    auto m2 = ManifestBuilder::build(req, r2, det, sw);
    EXPECT_EQ(m1.resultHash, m2.resultHash);
}
