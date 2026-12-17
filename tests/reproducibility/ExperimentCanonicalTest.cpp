#include <gtest/gtest.h>
#include "../../src/reproducibility/ExperimentCanonical.h"
#include "../../src/application/ExperimentRequest.h"

using namespace ahs::reproducibility;
using namespace ahs::app;

TEST(ExperimentCanonicalTest, EmptyWorkloadCanonical) {
    ExperimentRequest req;
    req.scheduler = "fcfs";
    req.coreCount = 1;
    auto c1 = ExperimentCanonical::canonicalize(req);
    auto c2 = ExperimentCanonical::canonicalize(req);
    EXPECT_EQ(c1, c2);
    EXPECT_NE(c1.find("scheduler=fcfs"), std::string::npos);
}

TEST(ExperimentCanonicalTest, TaskOrderingIsDeterministic) {
    ExperimentRequest a, b;
    a.scheduler = "edf";
    a.coreCount = 2;
    b.scheduler = "edf";
    b.coreCount = 2;
    // Same tasks but inserted in different order
    TaskSpec t1; t1.id=2; t1.arrival=0; t1.priority=1; t1.deadline=10; t1.period=10; t1.wcet=3; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t1.phases.push_back(_ps); };
    TaskSpec t2; t2.id=1; t2.arrival=0; t2.priority=2; t2.deadline=20; t2.period=20; t2.wcet=5; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 5; t2.phases.push_back(_ps); };
    a.workload.tasks = {t1, t2};
    b.workload.tasks = {t2, t1};
    auto ca = ExperimentCanonical::canonicalize(a);
    auto cb = ExperimentCanonical::canonicalize(b);
    EXPECT_EQ(ca, cb) << "canonical must sort tasks by id";
}

TEST(ExperimentCanonicalTest, SchedulerNormalized) {
    ExperimentRequest a, b;
    a.scheduler = "gedf";
    a.coreCount = 2;
    b.scheduler = "phase17";
    b.coreCount = 2;
    auto ca = ExperimentCanonical::canonicalize(a);
    auto cb = ExperimentCanonical::canonicalize(b);
    EXPECT_EQ(ca, cb) << "gedf and phase17 should canonicalize to same";
}

TEST(ExperimentCanonicalTest, MetadataOrdering) {
    ExperimentRequest a, b;
    a.scheduler = "fcfs";
    b.scheduler = "fcfs";
    a.metadata["z"] = "1";
    a.metadata["a"] = "2";
    b.metadata["a"] = "2";
    b.metadata["z"] = "1";
    auto ca = ExperimentCanonical::canonicalize(a);
    auto cb = ExperimentCanonical::canonicalize(b);
    EXPECT_EQ(ca, cb);
}

TEST(ExperimentCanonicalTest, TextDelimitersCannotAliasTheRequest) {
    ExperimentRequest first, second;
    first.metadata["a"] = "x,b=y";
    second.metadata = {{"a", "x"}, {"b", "y"}};
    EXPECT_EQ(ExperimentCanonical::canonicalize(first, true), ExperimentCanonical::canonicalize(second, true));
    EXPECT_NE(ExperimentCanonical::canonicalize(first), ExperimentCanonical::canonicalize(second));
}

TEST(ExperimentCanonicalTest, HashIsDeterministic) {
    std::string s = "test canonical";
    auto h1 = ExperimentCanonical::hash(s);
    auto h2 = ExperimentCanonical::hash(s);
    EXPECT_EQ(h1, h2);
    EXPECT_EQ(h1.size(), 16u);
}

TEST(ExperimentCanonicalTest, WorkloadHashDeterministic) {
    ExperimentRequest req;
    req.scheduler = "fcfs";
    TaskSpec t; t.id=1; t.arrival=0; t.priority=1; t.deadline=10; t.period=10; t.wcet=3; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    auto h1 = ExperimentCanonical::workloadHash(req);
    auto h2 = ExperimentCanonical::workloadHash(req);
    EXPECT_EQ(h1, h2);
}

TEST(ExperimentCanonicalTest, SeedAndRepetitionInCanonical) {
    ExperimentRequest a, b;
    a.scheduler = "fcfs";
    b.scheduler = "fcfs";
    a.seed = 42;
    b.seed = 43;
    auto ca = ExperimentCanonical::canonicalize(a);
    auto cb = ExperimentCanonical::canonicalize(b);
    EXPECT_NE(ca, cb);
    a.seed = std::nullopt;
    b.seed = std::nullopt;
    a.repetition = 1;
    b.repetition = 2;
    ca = ExperimentCanonical::canonicalize(a);
    cb = ExperimentCanonical::canonicalize(b);
    EXPECT_NE(ca, cb);
}
