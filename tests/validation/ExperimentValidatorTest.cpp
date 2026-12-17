#include <gtest/gtest.h>
#include "../../src/validation/ExperimentValidator.h"
#include "../../src/application/ExperimentService.h"
#include "../../src/reproducibility/SoftwareIdentity.h"
#include "../../src/reproducibility/ExperimentIdentity.h"
#include "../../src/reproducibility/ExperimentManifest.h"

using namespace ahs::validation;
using namespace ahs::app;

TEST(ExperimentValidatorTest, ChecksWideCapacityAndRejectsNegativeCompletion) {
    ExperimentResult result;
    result.status = ExperimentResult::Status::SUCCESS;
    result.executed = true;
    result.scheduler = "fcfs";
    result.coreCount = 3;
    result.totalTime = 1'000'000'000;
    result.busyTime = 1'000'000'000;
    result.idleTime = 2'000'000'000;
    result.capacityUtilization = 1.0 / 3.0;
    result.perCore = {{0, 1'000'000'000, 0, 1.0}, {1, 0, 1'000'000'000, 0.0},
                      {2, 0, 1'000'000'000, 0.0}};
    EXPECT_TRUE(ExperimentValidator::validate(result).valid);
    result.completions.emplace(1, -1);
    EXPECT_FALSE(ExperimentValidator::validate(result).valid);
}

TEST(ExperimentValidatorTest, ValidResultPasses) {
    ExperimentRequest req;
    req.scheduler = "edf";
    req.coreCount = 2;
    TaskSpec t; t.id=1; t.arrival=0; t.priority=1; t.deadline=10; t.period=10; t.wcet=3; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    ASSERT_TRUE(result.workloadSnapshot);
    auto report = ExperimentValidator::validate(req, *result.workloadSnapshot, result);
    EXPECT_TRUE(report.valid) << (report.errors.empty() ? "" : report.errors[0]);
}

TEST(ExperimentValidatorTest, DetectsTaskCountMismatch) {
    ExperimentRequest req;
    req.scheduler = "fcfs";
    TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 5; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    ASSERT_TRUE(result.workloadSnapshot);
    // Tamper result taskCount
    auto tampered = result;
    tampered.taskCount = 999;
    auto report = ExperimentValidator::validate(req, *result.workloadSnapshot, tampered);
    EXPECT_FALSE(report.valid);
    EXPECT_NE(report.errors.size(), 0u);
}

TEST(ExperimentValidatorTest, DetectsBusyIdleMismatch) {
    ExperimentRequest req;
    req.scheduler = "fcfs";
    TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 5; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    auto tampered = result;
    tampered.busyTime = 9999;
    auto report = ExperimentValidator::validate(tampered);
    EXPECT_FALSE(report.valid);
}

TEST(ExperimentValidatorTest, DetectsCoreCountMismatch) {
    ExperimentRequest req;
    req.scheduler = "fcfs";
    req.coreCount = 2;
    TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 5; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    auto tampered = result;
    tampered.coreCount = 99;
    auto report = ExperimentValidator::validate(tampered);
    EXPECT_FALSE(report.valid);
}

TEST(ExperimentValidatorTest, EmptyWorkloadValid) {
    ExperimentRequest req;
    req.scheduler = "fcfs";
    req.coreCount = 1;
    // empty tasks
    ExperimentService svc;
    auto result = svc.run(req);
    auto report = ExperimentValidator::validate(result);
    EXPECT_TRUE(report.valid) << (report.errors.empty() ? "" : report.errors[0]);
}

TEST(ExperimentValidatorTest, ManifestTraceability) {
    ExperimentRequest req;
    req.scheduler = "edf";
    req.coreCount = 1;
    TaskSpec t; t.id=1; t.arrival=0; t.priority=1; t.deadline=10; t.period=10; t.wcet=3; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    ASSERT_TRUE(result.workloadSnapshot);
    ahs::reproducibility::SoftwareIdentity sw = ahs::reproducibility::SoftwareIdentity::current();
    auto det = ahs::reproducibility::ExperimentIdentityGenerator::generate(req, *result.workloadSnapshot, sw);
    auto manifest = ahs::reproducibility::ManifestBuilder::build(req, result, det, sw);
    auto report = ExperimentValidator::validateManifest(manifest, result);
    EXPECT_TRUE(report.valid) << (report.errors.empty() ? "" : report.errors[0]);
    // Tamper resultHash
    auto badManifest = manifest;
    badManifest.resultHash = "badhash";
    auto badReport = ExperimentValidator::validateManifest(badManifest, result);
    EXPECT_FALSE(badReport.valid);
}

TEST(ExperimentValidatorTest, CrossValidationUtilization) {
    ExperimentRequest req;
    req.scheduler = "fcfs";
    TaskSpec t; t.id=1; t.arrival=0; t.priority=1; t.deadline=10; t.period=10; t.wcet=5; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 5; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    ASSERT_TRUE(result.workloadSnapshot);
    // Tamper utilization
    auto tampered = result;
    tampered.utilization = 999.0;
    auto report = ExperimentValidator::validate(req, *result.workloadSnapshot, tampered);
    EXPECT_FALSE(report.valid);
}

TEST(ExperimentValidatorTest, InvalidSchedulerRejected) {
    ExperimentRequest req;
    req.scheduler = "invalid_sched";
    TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    // Result should be validation failed, but validator should also reject
    auto report = ExperimentValidator::validate(result);
    // For failed status, validator may still check scheduler valid
    // We check that a result with invalid scheduler is considered invalid
    ahs::app::ExperimentResult bad = result;
    bad.scheduler = "bad";
    bad.status = ExperimentResult::Status::SUCCESS;
    auto r2 = ExperimentValidator::validate(bad);
    EXPECT_FALSE(r2.valid);
}
