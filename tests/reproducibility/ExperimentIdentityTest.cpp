#include <gtest/gtest.h>
#include "../../src/reproducibility/ExperimentIdentity.h"
#include "../../src/reproducibility/SoftwareIdentity.h"
#include "../../src/workload/Workload.h"
#include "../../src/core/Task.h"

using namespace ahs::reproducibility;
using namespace ahs::app;

TEST(ExperimentIdentityTest, SameConfigSameIdentity) {
    ExperimentRequest req;
    req.scheduler = "edf";
    req.coreCount = 2;
    TaskSpec t; t.id=1; t.arrival=0; t.priority=1; t.deadline=10; t.period=10; t.wcet=3; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ahs::Workload wl;
    ahs::Task task(1, 0, 1);
    task.addPhase(ahs::PhaseType::CPU, 3);
    wl.addTask(task);
    SoftwareIdentity sw = SoftwareIdentity::current();
    auto id1 = ExperimentIdentityGenerator::generate(req, wl, sw);
    auto id2 = ExperimentIdentityGenerator::generate(req, wl, sw);
    EXPECT_EQ(id1.experimentId, id2.experimentId);
    EXPECT_EQ(id1.configHash, id2.configHash);
    EXPECT_EQ(id1.workloadHash, id2.workloadHash);
    EXPECT_EQ(id1.fullHash, id2.fullHash);
}

TEST(ExperimentIdentityTest, DifferentSchedulerDifferentIdentity) {
    ExperimentRequest a, b;
    a.scheduler = "fcfs"; b.scheduler = "edf";
    a.coreCount = 1; b.coreCount = 1;
    ahs::Workload wl;
    ahs::Task task(1,0,1); task.addPhase(ahs::PhaseType::CPU, 3); wl.addTask(task);
    SoftwareIdentity sw = SoftwareIdentity::current();
    auto ida = ExperimentIdentityGenerator::generate(a, wl, sw);
    auto idb = ExperimentIdentityGenerator::generate(b, wl, sw);
    EXPECT_NE(ida.experimentId, idb.experimentId);
    EXPECT_NE(ida.configHash, idb.configHash);
}

TEST(ExperimentIdentityTest, DifferentCoreCountDifferentIdentity) {
    ExperimentRequest a, b;
    a.scheduler = "fcfs"; a.coreCount = 1;
    b.scheduler = "fcfs"; b.coreCount = 2;
    ahs::Workload wl;
    ahs::Task task(1,0,1); task.addPhase(ahs::PhaseType::CPU, 3); wl.addTask(task);
    SoftwareIdentity sw = SoftwareIdentity::current();
    auto ida = ExperimentIdentityGenerator::generate(a, wl, sw);
    auto idb = ExperimentIdentityGenerator::generate(b, wl, sw);
    EXPECT_NE(ida.experimentId, idb.experimentId);
}

TEST(ExperimentIdentityTest, TaskOrderIndependent) {
    ExperimentRequest a, b;
    a.scheduler = "fcfs"; b.scheduler = "fcfs";
    TaskSpec t1; t1.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t1.phases.push_back(_ps); };
    TaskSpec t2; t2.id=2; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 5; t2.phases.push_back(_ps); };
    a.workload.tasks = {t1, t2};
    b.workload.tasks = {t2, t1};
    ahs::Workload wla, wlb;
    ahs::Task ta1(1,0,1); ta1.addPhase(ahs::PhaseType::CPU, 3); wla.addTask(ta1);
    ahs::Task ta2(2,0,1); ta2.addPhase(ahs::PhaseType::CPU, 5); wla.addTask(ta2);
    ahs::Task tb1(2,0,1); tb1.addPhase(ahs::PhaseType::CPU, 5); wlb.addTask(tb1);
    ahs::Task tb2(1,0,1); tb2.addPhase(ahs::PhaseType::CPU, 3); wlb.addTask(tb2);
    SoftwareIdentity sw = SoftwareIdentity::current();
    auto ida = ExperimentIdentityGenerator::generate(a, wla, sw);
    auto idb = ExperimentIdentityGenerator::generate(b, wlb, sw);
    EXPECT_EQ(ida.experimentId, idb.experimentId);
}

TEST(ExperimentIdentityTest, ExperimentIdFormat) {
    ExperimentRequest req;
    req.scheduler = "fcfs";
    ahs::Workload wl;
    ahs::Task task(1,0,1); task.addPhase(ahs::PhaseType::CPU, 3); wl.addTask(task);
    SoftwareIdentity sw = SoftwareIdentity::current();
    auto id = ExperimentIdentityGenerator::generate(req, wl, sw);
    EXPECT_TRUE(id.experimentId.rfind("EXP-", 0) == 0);
    EXPECT_EQ(id.experimentId.size(), 12u); // EXP- + 8 hex
}
