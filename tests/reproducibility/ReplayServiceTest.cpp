#include <gtest/gtest.h>
#include "../../src/reproducibility/ReplayService.h"
#include "../../src/reproducibility/ExperimentStore.h"
#include "../../src/application/ExperimentService.h"
#include <filesystem>
#include <fstream>

using namespace ahs::reproducibility;
using namespace ahs::app;

TEST(ReplayServiceTest, ReplayIdentical) {
    ExperimentStore store("experiments_replay_test1");
    std::filesystem::remove_all("experiments_replay_test1");
    ExperimentRequest req;
    req.scheduler = "edf";
    req.coreCount = 2;
    TaskSpec t; t.id=1; t.arrival=0; t.priority=1; t.deadline=10; t.period=10; t.wcet=3; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    ASSERT_EQ(result.status, ExperimentResult::Status::SUCCESS);
    std::string err;
    ASSERT_TRUE(store.store(req, result, err)) << err;
    auto ids = store.listIds();
    ASSERT_EQ(ids.size(), 1u);
    auto replay = ReplayService::replay(ids[0], store);
    EXPECT_TRUE(replay.success);
    EXPECT_TRUE(replay.identical) << replay.diff;
    EXPECT_TRUE(replay.validation.valid) << (replay.validation.errors.empty() ? "" : replay.validation.errors[0]);
    std::filesystem::remove_all("experiments_replay_test1");
}

TEST(ReplayServiceTest, ReplayDeterministicAcrossRuns) {
    ExperimentStore store("experiments_replay_test2");
    std::filesystem::remove_all("experiments_replay_test2");
    ExperimentRequest req;
    req.scheduler = "fcfs";
    TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 4; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    std::string err;
    ASSERT_TRUE(store.store(req, result, err));
    auto ids = store.listIds();
    auto r1 = ReplayService::replay(ids[0], store);
    auto r2 = ReplayService::replay(ids[0], store);
    EXPECT_EQ(r1.identical, r2.identical);
    EXPECT_EQ(r1.replayedResult.totalTime, r2.replayedResult.totalTime);
    std::filesystem::remove_all("experiments_replay_test2");
}

TEST(ReplayServiceTest, ReplayWithDifferentSeedNotIdentical) {
    // This tests that different seed would produce different workload hash, but our generic experiment has no seed,
    // so we test by modifying the stored request to have different task
    ExperimentStore store("experiments_replay_test3");
    std::filesystem::remove_all("experiments_replay_test3");
    ExperimentRequest req;
    req.scheduler = "fcfs";
    TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    std::string err;
    ASSERT_TRUE(store.store(req, result, err));
    auto ids = store.listIds();
    // Tamper the stored request to have different CPU duration, then replay should still succeed but not be identical to original manifest?
    // Actually replay uses the tampered request, so it will produce a different result than original manifest's resultHash, so identical should be false
    std::string reqPath = store.pathFor(ids[0]) + "/request.json";
    std::string content = ExperimentStore::readFileText(reqPath);
    // Change duration from 3 to 10
    size_t pos = content.find("\"duration\":3");
    if (pos != std::string::npos) {
        content.replace(pos, 13, "\"duration\":10");
        std::ofstream out(reqPath, std::ios::trunc);
        out << content;
    }
    auto replay = ReplayService::replay(ids[0], store);
    // Replay runs the tampered request; it may succeed or fail, but in either case identical should be false
    // The replayed result will be different from original manifest's result, so identical false
    // We check that replay correctly detects non-identical, regardless of success flag
    if (!replay.success) {
        std::cout << "Replay failed as expected due to tamper: " << replay.error << " diff: " << replay.diff << std::endl;
    }
    EXPECT_FALSE(replay.identical) << "tampered workload should not be identical, diff: " << replay.diff << " error: " << replay.error;
    std::filesystem::remove_all("experiments_replay_test3");
}

TEST(ReplayServiceTest, ReplayMissingExperiment) {
    ExperimentStore store("experiments_replay_test4");
    std::filesystem::remove_all("experiments_replay_test4");
    auto res = ReplayService::replay("NON_EXISTENT", store);
    EXPECT_FALSE(res.success);
    EXPECT_FALSE(res.identical);
    EXPECT_FALSE(res.error.empty());
}
