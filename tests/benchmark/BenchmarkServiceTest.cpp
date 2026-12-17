#include <gtest/gtest.h>
#include "../../src/api/BenchmarkRequestMapper.h"
#include "../../src/api/BenchmarkResponseMapper.h"
#include "../../src/benchmark/BenchmarkRunner.h"
#include "../../src/benchmark/BenchmarkValidator.h"
#include "../../src/api/ApiJson.h"

using namespace ahs::api;
using namespace ahs::benchmark;

TEST(BenchmarkServiceTest, MapperValidConfig) {
    BenchmarkRequestMapper mapper;
    JsonValue doc = JsonValue::makeObject();
    doc.put("profiles", []{ JsonValue a=JsonValue::makeArray(); a.push(JsonValue::makeString("balanced")); a.push(JsonValue::makeString("cpu-bound")); return a; }());
    doc.put("schedulers", []{ JsonValue a=JsonValue::makeArray(); a.push(JsonValue::makeString("fcfs")); a.push(JsonValue::makeString("gedf")); return a; }());
    doc.put("cores", []{ JsonValue a=JsonValue::makeArray(); a.push(JsonValue::makeInteger(1)); a.push(JsonValue::makeInteger(2)); return a; }());
    doc.put("seeds", []{ JsonValue a=JsonValue::makeArray(); a.push(JsonValue::makeInteger(42)); return a; }());
    doc.put("task_count", JsonValue::makeInteger(4));
    doc.put("repetitions", JsonValue::makeInteger(1));
    doc.put("benchmark_id", JsonValue::makeString("BM-TEST-VALID"));
    ApiError err;
    auto cfg = mapper.map(doc, err);
    ASSERT_TRUE(cfg.has_value()) << err.message;
    EXPECT_EQ(cfg->profiles.size(), 2u);
    EXPECT_EQ(cfg->schedulers.size(), 2u);
    EXPECT_EQ(cfg->cores.size(), 2u);
    EXPECT_EQ(cfg->taskCount, 4);
    std::string vErr;
    EXPECT_TRUE(cfg->validate(vErr)) << vErr;
}

TEST(BenchmarkServiceTest, MapperDefaults) {
    BenchmarkRequestMapper mapper;
    JsonValue doc = JsonValue::makeObject();
    // empty object should use defaults and still be valid
    ApiError err;
    auto cfg = mapper.map(doc, err);
    ASSERT_TRUE(cfg.has_value()) << err.message;
    EXPECT_FALSE(cfg->profiles.empty());
    EXPECT_FALSE(cfg->schedulers.empty());
    EXPECT_FALSE(cfg->cores.empty());
    EXPECT_FALSE(cfg->seeds.empty());
}

TEST(BenchmarkServiceTest, MapperRejectsUnknownField) {
    BenchmarkRequestMapper mapper;
    JsonValue doc = JsonValue::makeObject();
    doc.put("profiles", []{ JsonValue a=JsonValue::makeArray(); a.push(JsonValue::makeString("balanced")); return a; }());
    doc.put("bogus", JsonValue::makeInteger(1));
    ApiError err;
    auto cfg = mapper.map(doc, err);
    ASSERT_FALSE(cfg.has_value());
    EXPECT_EQ(err.code, "unknown_field");
    EXPECT_EQ(err.field, "bogus");
}

TEST(BenchmarkServiceTest, MapperRejectsInvalidProfile) {
    BenchmarkRequestMapper mapper;
    JsonValue doc = JsonValue::makeObject();
    doc.put("profiles", []{ JsonValue a=JsonValue::makeArray(); a.push(JsonValue::makeString("nope")); return a; }());
    ApiError err;
    auto cfg = mapper.map(doc, err);
    ASSERT_FALSE(cfg.has_value());
    EXPECT_EQ(err.code, "invalid_profile");
}

TEST(BenchmarkServiceTest, MapperRejectsInvalidScheduler) {
    BenchmarkRequestMapper mapper;
    JsonValue doc = JsonValue::makeObject();
    doc.put("schedulers", []{ JsonValue a=JsonValue::makeArray(); a.push(JsonValue::makeString("badSched")); return a; }());
    ApiError err;
    auto cfg = mapper.map(doc, err);
    ASSERT_FALSE(cfg.has_value());
    EXPECT_EQ(err.code, "invalid_scheduler");
}

TEST(BenchmarkServiceTest, MapperRejectsDuplicate) {
    BenchmarkRequestMapper mapper;
    JsonValue doc = JsonValue::makeObject();
    doc.put("schedulers", []{ JsonValue a=JsonValue::makeArray(); a.push(JsonValue::makeString("fcfs")); a.push(JsonValue::makeString("fcfs")); return a; }());
    ApiError err;
    auto cfg = mapper.map(doc, err);
    ASSERT_FALSE(cfg.has_value());
    EXPECT_EQ(err.code, "duplicate_scheduler");
}

TEST(BenchmarkServiceTest, MapperRejectsCoreOutOfRange) {
    BenchmarkRequestMapper mapper;
    JsonValue doc = JsonValue::makeObject();
    doc.put("cores", []{ JsonValue a=JsonValue::makeArray(); a.push(JsonValue::makeInteger(0)); return a; }());
    ApiError err;
    auto cfg = mapper.map(doc, err);
    ASSERT_FALSE(cfg.has_value());
    EXPECT_EQ(err.code, "core_count_too_small");
    doc = JsonValue::makeObject();
    doc.put("cores", []{ JsonValue a=JsonValue::makeArray(); a.push(JsonValue::makeInteger(65)); return a; }());
    cfg = mapper.map(doc, err);
    ASSERT_FALSE(cfg.has_value());
    EXPECT_EQ(err.code, "core_count_too_large");
}

TEST(BenchmarkServiceTest, MapperRejectsTaskCountTooLarge) {
    BenchmarkRequestMapper mapper;
    JsonValue doc = JsonValue::makeObject();
    doc.put("task_count", JsonValue::makeInteger(101));
    ApiError err;
    auto cfg = mapper.map(doc, err);
    ASSERT_FALSE(cfg.has_value());
}

TEST(BenchmarkServiceTest, MapperBenchmarkIdValidation) {
    BenchmarkRequestMapper mapper;
    JsonValue doc = JsonValue::makeObject();
    doc.put("benchmark_id", JsonValue::makeString("bad id!"));
    ApiError err;
    auto cfg = mapper.map(doc, err);
    ASSERT_FALSE(cfg.has_value());
    EXPECT_EQ(err.code, "invalid_benchmark_id");
}

TEST(BenchmarkServiceTest, ResponseMapperProducesValidDataset) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced"};
    cfg.schedulers = {"fcfs","edf"};
    cfg.cores = {1};
    cfg.seeds = {42};
    cfg.taskCount = 3;
    cfg.benchmarkId = "RESP-MAP-TEST";
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    BenchmarkResponseMapper mapper;
    JsonValue doc = mapper.mapDataset(ds);
    // Must contain authoritative fields
    EXPECT_NE(doc.find("benchmark_id"), nullptr);
    EXPECT_NE(doc.find("config"), nullptr);
    EXPECT_NE(doc.find("summary"), nullptr);
    EXPECT_NE(doc.find("runs"), nullptr);
    EXPECT_NE(doc.find("comparison"), nullptr);
    auto* runs = doc.find("runs");
    ASSERT_TRUE(runs->isArray());
    EXPECT_EQ(runs->size(), 2u);
    auto& first = (*runs->asArray())[0];
    EXPECT_NE(first.find("metrics"), nullptr);
    auto* metrics = first.find("metrics");
    EXPECT_NE(metrics->find("total_time"), nullptr);
    EXPECT_NE(metrics->find("capacity_utilization"), nullptr);
    // Derived fields present
    EXPECT_NE(metrics->find("derived_throughput_DERIVED"), nullptr);
    EXPECT_NE(metrics->find("derived_success_rate_DERIVED"), nullptr);
    // Comparison has suitability
    auto* comp = doc.find("comparison");
    ASSERT_TRUE(comp->isArray());
    EXPECT_EQ(comp->size(), 2u);
    for (auto& row: *comp->asArray()) {
        EXPECT_NE(row.find("scheduler"), nullptr);
        EXPECT_NE(row.find("score"), nullptr);
        EXPECT_NE(row.find("suitability"), nullptr);
    }
}

TEST(BenchmarkServiceTest, ResponseMapperProfiles) {
    BenchmarkResponseMapper mapper;
    JsonValue doc = mapper.mapProfiles();
    auto* profiles = doc.find("profiles");
    ASSERT_NE(profiles, nullptr);
    ASSERT_TRUE(profiles->isArray());
    EXPECT_GE(profiles->size(), 5u);
    // No phase ids exposed? Profiles are not scheduler aliases, just profiles; ensure at least balanced exists
    bool hasBalanced=false;
    for (auto& p: *profiles->asArray()) {
        const std::string* id = p.find("id")? p.find("id")->asString():nullptr;
        if (id && *id=="balanced") hasBalanced=true;
    }
    EXPECT_TRUE(hasBalanced);
}

TEST(BenchmarkServiceTest, MultiProfileMultiCoreMultiScheduler) {
    BenchmarkConfig cfg;
    cfg.profiles = {"balanced","cpu-bound"};
    cfg.schedulers = {"fcfs","edf","gedf"};
    cfg.cores = {1,2};
    cfg.seeds = {42,43};
    cfg.taskCount = 3;
    cfg.repetitions = 1;
    std::string err;
    auto ds = BenchmarkRunner::run(cfg, err);
    ASSERT_TRUE(err.empty());
    EXPECT_EQ(ds.runs.size(), 24u); // 2*3*2*2
    auto issues = BenchmarkValidator::validateDataset(ds);
    EXPECT_TRUE(issues.empty()) << issues[0];
    // Check comparison aggregation counts
    BenchmarkResponseMapper mapper;
    JsonValue doc = mapper.mapDataset(ds);
    auto* comp = doc.find("comparison");
    EXPECT_EQ(comp->size(), 3u);
}

TEST(BenchmarkServiceTest, EmptyDatasetValidationFails) {
    BenchmarkDataset empty;
    auto issues = BenchmarkValidator::validateDataset(empty);
    EXPECT_FALSE(issues.empty());
}
