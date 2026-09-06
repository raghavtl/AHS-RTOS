#include <gtest/gtest.h>
#include "../../src/reproducibility/ExperimentStore.h"
#include "../../src/application/ExperimentService.h"
#include <filesystem>
#include <fstream>

using namespace ahs::reproducibility;
using namespace ahs::app;

TEST(ExperimentStoreTest, StoreAndList) {
    ExperimentStore store("experiments_test_store");
    std::filesystem::remove_all("experiments_test_store");
    ExperimentRequest req;
    req.scheduler = "fcfs";
    TaskSpec t; t.id=1; t.arrival=0; t.priority=1; t.deadline=10; t.period=10; t.wcet=3; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    ASSERT_EQ(result.status, ExperimentResult::Status::SUCCESS);
    std::string err;
    EXPECT_TRUE(store.store(req, result, err)) << err;
    auto ids = store.listIds();
    EXPECT_EQ(ids.size(), 1u);
    EXPECT_TRUE(store.exists(ids[0]));
    EXPECT_FALSE(store.isCorrupted(ids[0]));
    std::string details;
    EXPECT_FALSE(store.isStale(ids[0], details)) << details;
    auto manifest = store.loadManifest(ids[0]);
    ASSERT_TRUE(manifest.has_value());
    EXPECT_EQ(manifest->scheduler, "fcfs");
    std::filesystem::remove_all("experiments_test_store");
}

TEST(ExperimentStoreTest, CorruptionDetection) {
    ExperimentStore store("experiments_test_store2");
    std::filesystem::remove_all("experiments_test_store2");
    ExperimentRequest req;
    req.scheduler = "edf";
    req.coreCount = 1;
    TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 4; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    std::string err;
    ASSERT_TRUE(store.store(req, result, err));
    auto ids = store.listIds();
    ASSERT_EQ(ids.size(), 1u);
    // Corrupt manifest
    std::string path = store.pathFor(ids[0]) + "/manifest.json";
    {
        std::ofstream out(path, std::ios::trunc);
        out << "not json";
    }
    EXPECT_TRUE(store.isCorrupted(ids[0]));
    std::filesystem::remove_all("experiments_test_store2");
}

TEST(ExperimentStoreTest, StaleDetection) {
    ExperimentStore store("experiments_test_store3");
    std::filesystem::remove_all("experiments_test_store3");
    ExperimentRequest req;
    req.scheduler = "fcfs";
    TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 3; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    std::string err;
    ASSERT_TRUE(store.store(req, result, err));
    auto ids = store.listIds();
    ASSERT_EQ(ids.size(), 1u);
    // Tamper request to make stale (change task id)
    std::string reqPath = store.pathFor(ids[0]) + "/request.json";
    std::string content = ExperimentStore::readFileText(reqPath);
    // Change id from 1 to 99
    size_t pos = content.find("\"id\":1");
    if (pos != std::string::npos) {
        content.replace(pos, 6, "\"id\":99");
        std::ofstream out(reqPath, std::ios::trunc);
        out << content;
    }
    std::string details;
    EXPECT_TRUE(store.isStale(ids[0], details));
    EXPECT_NE(details.find("workload"), std::string::npos);
    std::filesystem::remove_all("experiments_test_store3");
}

TEST(ExperimentStoreTest, ResultMutationDetection) {
    ExperimentStore store("experiments_test_store_mutation");
    std::filesystem::remove_all("experiments_test_store_mutation");
    ExperimentRequest req;
    req.scheduler = "edf";
    req.coreCount = 1;
    TaskSpec t; t.id=1; t.arrival=0; t.priority=1; t.deadline=20; t.period=20; t.wcet=5;
    { ahs::app::PhaseSpec ps; ps.type = ahs::PhaseType::CPU; ps.duration = 5; t.phases.push_back(ps); }
    req.workload.tasks = {t};
    ExperimentService svc;
    auto result = svc.run(req);
    ASSERT_EQ(result.status, ExperimentResult::Status::SUCCESS);
    std::string err;
    ASSERT_TRUE(store.store(req, result, err)) << err;
    auto ids = store.listIds();
    ASSERT_EQ(ids.size(), 1u);

    // Verify not stale initially
    std::string details;
    EXPECT_FALSE(store.isStale(ids[0], details)) << details;

    // Mutate result.json: change total_time to wrong value
    std::string resultPath = store.pathFor(ids[0]) + "/result.json";
    std::string content = ExperimentStore::readFileText(resultPath);
    // Replace total_time value with 9999 (corrupted)
    size_t pos = content.find("\"total_time\":");
    if (pos != std::string::npos) {
        // Find the number after the colon
        size_t numStart = content.find_first_of("0123456789", pos + 13);
        size_t numEnd = content.find_first_not_of("0123456789", numStart);
        if (numStart != std::string::npos && numEnd != std::string::npos) {
            content.replace(numStart, numEnd - numStart, "9999");
            std::ofstream out(resultPath, std::ios::trunc);
            out << content;
            out.close();
            // Now isStale should detect the mutation
            EXPECT_TRUE(store.isStale(ids[0], details)) << "Mutated result.json should be detected as stale";
            EXPECT_FALSE(details.empty()) << "Details should explain the mismatch";
        }
    }

    std::filesystem::remove_all("experiments_test_store_mutation");
}

TEST(ExperimentStoreTest, DeterministicStore) {
    ExperimentStore store("experiments_test_store4");
    std::filesystem::remove_all("experiments_test_store4");
    ExperimentRequest req;
    req.scheduler = "fcfs";
    TaskSpec t; t.id=1; { ahs::app::PhaseSpec _ps; _ps.type = ahs::PhaseType::CPU; _ps.duration = 5; t.phases.push_back(_ps); };
    req.workload.tasks = {t};
    ExperimentService svc;
    auto r1 = svc.run(req);
    auto r2 = svc.run(req);
    std::string err;
    // Store first, then second with same request should produce same deterministic hashes but different sequential ids?
    // Our store uses sequential id for path, but deterministic hashes inside should be same
    // For this test, we just check that two separate stores with same request produce same workloadHash
    SoftwareIdentity sw = SoftwareIdentity::current();
    auto det1 = ExperimentIdentityGenerator::generate(req, *r1.workloadSnapshot, sw);
    auto det2 = ExperimentIdentityGenerator::generate(req, *r2.workloadSnapshot, sw);
    EXPECT_EQ(det1.workloadHash, det2.workloadHash);
    EXPECT_EQ(det1.configHash, det2.configHash);
    std::filesystem::remove_all("experiments_test_store4");
}

TEST(ExperimentStoreTest, PathSanitization) {
    ExperimentStore store("experiments_test_store5");
    EXPECT_EQ(store.pathFor("EXP-001"), "experiments_test_store5/EXP-001");
    std::string p = store.pathFor("../evil");
    EXPECT_EQ(p.find(".."), std::string::npos);
    std::filesystem::remove_all("experiments_test_store5");
}
