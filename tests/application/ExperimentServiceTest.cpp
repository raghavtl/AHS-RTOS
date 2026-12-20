#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <vector>

#include "src/application/ExperimentService.h"
#include "src/application/ExperimentValidator.h"
#include "src/application/adapters/ResultAdapter.h"
#include "src/application/adapters/SchedulerAdapter.h"
#include "src/application/adapters/WorkloadAdapter.h"
#include "src/experiment/JsonResultWriter.h"
#include "src/execution/ExecutionEngine.h"
#include "src/realtime/SchedulabilityAnalyzer.h"
#include "src/scheduler/EDFScheduler.h"
#include "src/scheduler/HybridScheduler.h"
#include "src/workload/WorkloadParser.h"

using namespace ahs;
using namespace ahs::app;

namespace {

const char* kBasicWorkloadFile = "examples/workloads/basic_workload.txt";

ExperimentRequest basicRequest(std::string scheduler = "edf",
                               std::size_t cores = 1) {
    ExperimentRequest request;
    request.workload.file = kBasicWorkloadFile;
    request.scheduler = std::move(scheduler);
    request.coreCount = cores;
    return request;
}

ExperimentRequest inlineRequest(
    std::string scheduler,
    std::vector<TaskSpec> tasks,
    std::size_t cores = 1) {
    ExperimentRequest request;
    request.workload.tasks = std::move(tasks);
    request.scheduler = std::move(scheduler);
    request.coreCount = cores;
    return request;
}

TaskSpec makeTask(int id, int arrival, int deadline, int period,
                  std::vector<PhaseSpec> phases,
                  int priority = 0, int wcet = 0) {
    TaskSpec task;
    task.id = id;
    task.arrival = arrival;
    task.priority = priority;
    task.deadline = deadline;
    task.period = period;
    task.wcet = wcet;
    task.phases = std::move(phases);
    return task;
}

PhaseSpec cpu(int duration) { return {PhaseType::CPU, duration}; }
PhaseSpec io(int duration) { return {PhaseType::IO, duration}; }

std::string signature(const ExperimentResult& r) {
    std::ostringstream out;
    out << static_cast<int>(r.status) << "|" << r.scheduler << "|"
        << r.coreCount << "|" << r.workloadSource << "|" << r.taskCount
        << "|" << r.cpuDemand << "|" << r.ioDemand << "|"
        << r.resolvedScheduler << "|" << r.quantum << "|" << r.executed
        << "|" << r.skipReason << "|" << r.allCompleted << "|" << r.totalTime
        << "|" << r.busyTime << "|" << r.idleTime << "|"
        << r.capacityUtilization;
    for (const auto& core : r.perCore) {
        out << "|" << core.coreId << ":" << core.busyTime << ":"
            << core.idleTime;
    }
    for (const auto& [id, time] : r.completions) {
        out << "|c" << id << ":" << time;
    }
    out << "|m" << r.totalMigrations << "|s" << r.totalSteals;
    if (r.analyses.deadlines.has_value()) {
        out << "|dl"
            << (r.analyses.deadlines->taskResults.size() -
                r.analyses.deadlines->missedCount)
            << ":" << r.analyses.deadlines->missedCount;
    }
    if (r.analyses.feasibility.has_value()) {
        out << "|f" << *r.analyses.feasibility;
    }
    return out.str();
}

} // namespace

// ---------------------------------------------------------------------------
// Request / validation
// ---------------------------------------------------------------------------

TEST(ExperimentRequestTest, ValidFileRequestAccepts) {
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("edf"));
    EXPECT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    EXPECT_TRUE(result.errors.empty());
    EXPECT_EQ("edf", result.scheduler);
    EXPECT_EQ(1u, result.coreCount);
}

TEST(ExperimentRequestTest, ValidInlineRequestAccepts) {
    const ExperimentService service;
    const ExperimentResult result = service.run(inlineRequest(
        "fcfs",
        {makeTask(1, 0, 10, 10, {cpu(3), io(2), cpu(2)}),
         makeTask(2, 1, 20, 20, {cpu(4)})}));
    EXPECT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    EXPECT_EQ(2u, result.taskCount);
    EXPECT_EQ(9, result.cpuDemand);
    EXPECT_EQ(2, result.ioDemand);
}

TEST(ExperimentRequestTest, MissingSchedulerRejected) {
    const ExperimentService service;
    ExperimentRequest request = basicRequest();
    request.scheduler = "";
    const ExperimentResult result = service.run(request);
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    ASSERT_FALSE(result.errors.empty());
    EXPECT_EQ(ErrorCategory::Validation, result.errors[0].category);
    EXPECT_EQ("missing_scheduler", result.errors[0].code);
}

TEST(ExperimentRequestTest, InvalidSchedulerRejected) {
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("bogus"));
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    ASSERT_FALSE(result.errors.empty());
    EXPECT_EQ("invalid_scheduler", result.errors[0].code);
    EXPECT_EQ("bogus", result.errors[0].scheduler);
}

TEST(ExperimentRequestTest, ZeroCoresRejected) {
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("edf", 0));
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    EXPECT_EQ("core_count_too_small", result.errors[0].code);
}

TEST(ExperimentRequestTest, ExcessiveCoresRejected) {
    const ExperimentService service;
    const ExperimentResult result =
        service.run(basicRequest("edf", kMaxSimulatedCores + 1));
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    EXPECT_EQ("core_count_too_large", result.errors[0].code);
}

TEST(ExperimentRequestTest, MaximumCoresAccepted) {
    const ExperimentService service;
    const ExperimentResult result =
        service.run(basicRequest("edf", kMaxSimulatedCores));
    EXPECT_EQ(ExperimentResult::Status::SUCCESS, result.status);
}

TEST(ExperimentRequestTest, BothWorkloadSourcesRejected) {
    const ExperimentService service;
    ExperimentRequest request = basicRequest("edf");
    request.workload.tasks.push_back(makeTask(1, 0, 10, 10, {cpu(3)}));
    const ExperimentResult result = service.run(request);
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    EXPECT_EQ("conflicting_workload_sources", result.errors[0].code);
}

TEST(ExperimentRequestTest, MissingWorkloadFileRejected) {
    const ExperimentService service;
    ExperimentRequest request = basicRequest("edf");
    request.workload.file = "examples/workloads/does_not_exist.txt";
    const ExperimentResult result = service.run(request);
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    EXPECT_EQ("workload_file_not_found", result.errors[0].code);
}

TEST(ExperimentRequestTest, QuantumRequiresRoundRobin) {
    const ExperimentService service;
    ExperimentRequest request = basicRequest("edf");
    request.roundRobinQuantum = 3;
    const ExperimentResult result = service.run(request);
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    EXPECT_EQ("quantum_requires_round_robin", result.errors[0].code);

    ExperimentRequest fixedQuantum = basicRequest("rr4");
    fixedQuantum.roundRobinQuantum = 3;
    const ExperimentResult fixedQuantumResult = service.run(fixedQuantum);
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED,
              fixedQuantumResult.status);
    EXPECT_EQ("quantum_requires_round_robin",
              fixedQuantumResult.errors[0].code);
}

TEST(ExperimentRequestTest, NonPositiveQuantumRejected) {
    const ExperimentService service;
    ExperimentRequest request = basicRequest("rr");
    request.roundRobinQuantum = 0;
    const ExperimentResult result = service.run(request);
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    EXPECT_EQ("invalid_quantum", result.errors[0].code);
}

TEST(ExperimentRequestTest, RoundRobinQuantumOverrideAccepted) {
    const ExperimentService service;
    ExperimentRequest request = basicRequest("rr");
    request.roundRobinQuantum = 5;
    const ExperimentResult result = service.run(request);
    EXPECT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    EXPECT_EQ(5, result.quantum);
}

TEST(ExperimentRequestTest, DuplicateTaskIdsRejected) {
    const ExperimentService service;
    const ExperimentResult result = service.run(inlineRequest(
        "fcfs",
        {makeTask(1, 0, 10, 10, {cpu(3)}),
         makeTask(1, 0, 10, 10, {cpu(4)})}));
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    EXPECT_EQ("duplicate_task_id", result.errors[0].code);
}

TEST(ExperimentRequestTest, NegativeTaskFieldsRejected) {
    const ExperimentService service;
    const ExperimentResult result = service.run(inlineRequest(
        "fcfs",
        {makeTask(1, -1, 10, 10, {cpu(3)})}));
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    EXPECT_EQ("invalid_arrival", result.errors[0].code);
}

TEST(ExperimentRequestTest, NonPositivePhaseDurationRejected) {
    const ExperimentService service;
    const ExperimentResult result = service.run(inlineRequest(
        "fcfs",
        {makeTask(1, 0, 10, 10, {cpu(0)})}));
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    EXPECT_EQ("invalid_phase_duration", result.errors[0].code);
}

TEST(ExperimentRequestTest, ValidationCollectsAllErrors) {
    const ExperimentService service;
    ExperimentRequest request;
    request.scheduler = "nope";
    request.coreCount = 99;
    request.workload.tasks.push_back(makeTask(1, 0, 10, 10, {cpu(0)}));
    const ExperimentResult result = service.run(request);
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    EXPECT_GE(result.errors.size(), 3u);
}

// ---------------------------------------------------------------------------
// Workload adapter
// ---------------------------------------------------------------------------

TEST(WorkloadAdapterTest, InlineTasksPreserveEveryField) {
    const WorkloadAdapter adapter;
    const auto load = adapter.fromTasks(
        {makeTask(7, 3, 25, 30, {cpu(5), io(2), cpu(4)}, 9, 11)});
    ASSERT_FALSE(load.failed);
    ASSERT_EQ(1u, load.workload.taskCount());
    const Task& task = load.workload[0];
    EXPECT_EQ(7, task.getId());
    EXPECT_EQ(3, task.getArrivalTime());
    EXPECT_EQ(9, task.getPriority());
    EXPECT_EQ(25, task.getDeadline());
    EXPECT_EQ(30, task.getPeriod());
    EXPECT_EQ(11, task.getWcet());
    ASSERT_EQ(3u, task.getPhases().size());
    EXPECT_EQ(PhaseType::CPU, task.getPhases()[0].type);
    EXPECT_EQ(5, task.getPhases()[0].duration);
    EXPECT_EQ(PhaseType::IO, task.getPhases()[1].type);
    EXPECT_EQ(2, task.getPhases()[1].duration);
    EXPECT_EQ(PhaseType::CPU, task.getPhases()[2].type);
    EXPECT_EQ(4, task.getPhases()[2].duration);
}

TEST(WorkloadAdapterTest, FileLoadMatchesParser) {
    const WorkloadAdapter adapter;
    const auto load = adapter.fromFile(kBasicWorkloadFile);
    ASSERT_FALSE(load.failed);
    WorkloadParser parser(WorkloadAdapter::resolvePath(kBasicWorkloadFile));
    const Workload reference = parser.parse();
    ASSERT_TRUE(parser.succeeded());
    ASSERT_EQ(reference.taskCount(), load.workload.taskCount());
    for (std::size_t i = 0; i < reference.taskCount(); ++i) {
        EXPECT_EQ(reference[i].getId(), load.workload[i].getId());
        EXPECT_EQ(reference[i].getArrivalTime(),
                  load.workload[i].getArrivalTime());
        EXPECT_EQ(reference[i].getPriority(),
                  load.workload[i].getPriority());
        EXPECT_EQ(reference[i].getDeadline(),
                  load.workload[i].getDeadline());
        EXPECT_EQ(reference[i].getPeriod(),
                  load.workload[i].getPeriod());
        EXPECT_EQ(reference[i].getPhases().size(),
                  load.workload[i].getPhases().size());
    }
}

TEST(WorkloadAdapterTest, MissingFileFailsWithStructuredError) {
    const WorkloadAdapter adapter;
    const auto load = adapter.fromFile("no/such/file.txt");
    EXPECT_TRUE(load.failed);
    EXPECT_EQ(ErrorCategory::Workload, load.error.category);
    EXPECT_EQ("workload_parse_failed", load.error.code);
}

// ---------------------------------------------------------------------------
// Scheduler adapter
// ---------------------------------------------------------------------------

TEST(SchedulerAdapterTest, EverySupportedSchedulerMapsExactly) {
    const WorkloadAdapter workloadAdapter;
    const auto load = workloadAdapter.fromFile(kBasicWorkloadFile);
    ASSERT_FALSE(load.failed);
    const SchedulerAdapter adapter;
    const std::vector<std::pair<std::string, std::string>> expected = {
        {"lowestid", "LowestTaskId"},
        {"fcfs", "FCFS"},
        {"sjf", "SJF"},
        {"priority", "Priority"},
        {"rr", "RoundRobin"},
        {"rr4", "RoundRobin"},
        {"edf", "EDF"},
        {"rm", "RM"},
        {"hybrid", "Hybrid"},
        {"phase13", "Hybrid"},
        {"phase14", "Hybrid"},
        {"phase15", "Hybrid"},
    };
    for (const auto& [name, engineName] : expected) {
        ExperimentRequest request = basicRequest(name, 2);
        const SchedulerPlan plan = adapter.build(load.workload, request);
        ASSERT_NE(nullptr, plan.scheduler) << name;
        if (engineName == "Hybrid") {
            EXPECT_EQ(0, plan.scheduler->name().compare(0, 6, "Hybrid")) << name;
        } else {
            EXPECT_EQ(engineName, plan.scheduler->name()) << name;
        }
        EXPECT_TRUE(plan.skipReason.empty()) << name;
    }
    // phase16/17 resolve to the G-EDF engine configuration.
    for (const char* name : {"phase16", "phase17"}) {
        ExperimentRequest request = basicRequest(name, 2);
        const SchedulerPlan plan = adapter.build(load.workload, request);
        ASSERT_NE(nullptr, plan.scheduler) << name;
        EXPECT_EQ("EDF", plan.scheduler->name()) << name;
        EXPECT_TRUE(plan.globalScheduling) << name;
    }
}

TEST(SchedulerAdapterTest, UnsupportedSchedulerNeverMaps) {
    EXPECT_FALSE(parseSchedulerId("bogus").has_value());
    EXPECT_FALSE(parseSchedulerId("").has_value());
    EXPECT_FALSE(parseSchedulerId("multicore").has_value());
}

TEST(SchedulerAdapterTest, RoundRobinQuantumFollowsProjectConventions) {
    const WorkloadAdapter workloadAdapter;
    const auto load = workloadAdapter.fromFile(kBasicWorkloadFile);
    ASSERT_FALSE(load.failed);
    const SchedulerAdapter adapter;
    {
        const SchedulerPlan plan = adapter.build(load.workload, basicRequest("rr"));
        ASSERT_NE(nullptr, plan.scheduler);
        EXPECT_EQ(2, plan.scheduler->getQuantum());
        EXPECT_EQ(2, plan.quantum);
    }
    {
        const SchedulerPlan plan = adapter.build(load.workload, basicRequest("rr4"));
        ASSERT_NE(nullptr, plan.scheduler);
        EXPECT_EQ(4, plan.scheduler->getQuantum());
        EXPECT_EQ(4, plan.quantum);
    }
}

// ---------------------------------------------------------------------------
// Multicore configuration
// ---------------------------------------------------------------------------

TEST(MulticoreTest, SingleAndDualCoreRun) {
    const ExperimentService service;
    const ExperimentResult single = service.run(basicRequest("edf", 1));
    EXPECT_EQ(ExperimentResult::Status::SUCCESS, single.status);
    EXPECT_EQ(1u, single.perCore.size());
    const ExperimentResult dual = service.run(basicRequest("edf", 2));
    EXPECT_EQ(ExperimentResult::Status::SUCCESS, dual.status);
    EXPECT_EQ(2u, dual.perCore.size());
    EXPECT_EQ(dual.busyTime, dual.perCore[0].busyTime + dual.perCore[1].busyTime);
    EXPECT_EQ(dual.idleTime, dual.perCore[0].idleTime + dual.perCore[1].idleTime);
}

TEST(MulticoreTest, ConservationHolds) {
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("edf", 4));
    ASSERT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    int sumBusy = 0, sumIdle = 0;
    for (const auto& core : result.perCore) {
        sumBusy += core.busyTime;
        sumIdle += core.idleTime;
    }
    EXPECT_EQ(result.busyTime, sumBusy);
    EXPECT_EQ(result.idleTime, sumIdle);
    EXPECT_EQ(result.totalTime * 4, sumBusy + sumIdle);
}

// ---------------------------------------------------------------------------
// Service behavior
// ---------------------------------------------------------------------------

TEST(ExperimentServiceTest, FileWorkloadCompletes) {
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("edf"));
    ASSERT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    EXPECT_TRUE(result.executed);
    EXPECT_EQ(3u, result.taskCount);
    EXPECT_TRUE(result.allCompleted);
    EXPECT_EQ(3u, result.completions.size());
    EXPECT_EQ(result.cpuDemand, result.busyTime);
    EXPECT_EQ("edf", result.resolvedScheduler);
}

TEST(ExperimentServiceTest, InvalidRequestPropagatesStructuredError) {
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("bogus"));
    EXPECT_EQ(ExperimentResult::Status::VALIDATION_FAILED, result.status);
    ASSERT_FALSE(result.errors.empty());
    EXPECT_EQ("invalid_scheduler", result.errors[0].code);
    EXPECT_EQ("bogus", result.errors[0].scheduler);
}

TEST(ExperimentServiceTest, ResultContainsDeadlineInformation) {
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("edf"));
    ASSERT_TRUE(result.analyses.deadlines.has_value());
    const OverallDeadlineResult& deadlines = *result.analyses.deadlines;
    EXPECT_EQ(result.taskCount, deadlines.taskResults.size());
    std::size_t metCount = 0;
    for (const auto& entry : deadlines.taskResults) {
        if (entry.metDeadline) {
            ++metCount;
        }
    }
    EXPECT_EQ(result.taskCount - deadlines.missedCount, metCount);
}

TEST(ExperimentServiceTest, Phase17FeasibilityProduced) {
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("phase17", 2));
    ASSERT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    ASSERT_TRUE(result.analyses.gedf.has_value());
    ASSERT_TRUE(result.analyses.gedfMaxUtilization.has_value());
    ASSERT_TRUE(result.analyses.feasibility.has_value());
    EXPECT_NE("", *result.analyses.feasibility);
    EXPECT_EQ("G-EDF", result.resolvedScheduler);
}

TEST(ExperimentServiceTest, Phase15CountersCoherent) {
    const ExperimentService service;
    const ExperimentResult result =
        service.run(basicRequest("phase15", 2));
    ASSERT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    int migrations = 0, steals = 0;
    for (std::size_t c = 0; c < result.perCore.size(); ++c) {
        migrations += result.engineResult->migrationsPerCore()[c];
        steals += result.engineResult->stealsPerCore()[c];
    }
    EXPECT_EQ(result.totalMigrations, migrations);
    EXPECT_EQ(result.totalSteals, steals);
}

TEST(ExperimentServiceTest, AdaptiveModeResolvesToRecommendation) {
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("adaptive"));
    ASSERT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    ASSERT_TRUE(result.analyses.adaptiveRecommendation.has_value());
    EXPECT_NE("", result.resolvedScheduler);
}

// ---------------------------------------------------------------------------
// Empty workload semantics
// ---------------------------------------------------------------------------

TEST(EmptyWorkloadTest, ExplicitEmptyInlineWorkloadIsNotSubstituted) {
    const ExperimentService service;
    ExperimentRequest request = basicRequest("edf");
    request.workload.file.reset();
    // No tasks: an explicit empty workload.
    const ExperimentResult result = service.run(request);
    ASSERT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    EXPECT_EQ(0u, result.taskCount);
    EXPECT_EQ(0, result.cpuDemand);
    EXPECT_EQ("inline(empty)", result.workloadSource);
    EXPECT_TRUE(result.allCompleted);
}

TEST(EmptyWorkloadTest, EmptyWorkloadFileIsRespected) {
    const ExperimentService service;
    ExperimentRequest request = basicRequest("phase17", 2);
    request.workload.file = "examples/workloads/empty_workload.txt";
    const ExperimentResult result = service.run(request);
    ASSERT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    EXPECT_EQ(0u, result.taskCount);
    EXPECT_EQ("examples/workloads/empty_workload.txt",
              result.workloadSource);
}

// ---------------------------------------------------------------------------
// Golden reference: Phase 19 pipeline == CLI-equivalent engine wiring
// ---------------------------------------------------------------------------

TEST(GoldenReferenceTest, JsonMatchesCliEquivalentWiring) {
    // Phase 19 side: service request + Phase 18 serialization adapter.
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("edf"));
    ASSERT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    const ResultAdapter resultAdapter;
    std::ostringstream phase19Json;
    ASSERT_TRUE(resultAdapter.writePhase18Json(result, phase19Json));

    // Reference side: replicate the exact CLI wiring for `edf [file] --json`
    // (main.cpp runJsonDispatch plain-mode block) with the same engine.
    WorkloadParser parser(WorkloadAdapter::resolvePath(kBasicWorkloadFile));
    const Workload referenceWorkload = parser.parse();
    ASSERT_TRUE(parser.succeeded());
    const SchedulabilityAnalyzer schedulability;
    ahs::experiment::JsonExperimentData data;
    data.run.mode = "edf";
    data.run.scheduler = "edf";
    data.run.coreCount = 1;
    data.workloadSource = kBasicWorkloadFile;
    data.edfAnalysis =
        schedulability.analyze(referenceWorkload, RealtimePolicy::EDF);
    data.rmAnalysis = schedulability.analyze(
        referenceWorkload, RealtimePolicy::RATE_MONOTONIC);
    std::unique_ptr<Scheduler> scheduler = std::make_unique<EDFScheduler>();
    data.run.quantum = scheduler->getQuantum();
    ExecutionEngine engine(referenceWorkload, std::move(scheduler));
    const ExecutionResult referenceResult = engine.run();
    std::ostringstream referenceJson;
    ahs::experiment::writeExperimentJson(referenceJson, referenceWorkload,
                                         referenceResult, data);

    EXPECT_EQ(referenceJson.str(), phase19Json.str());
}

TEST(GoldenReferenceTest, JsonMatchesForHybridMode) {
    const ExperimentService service;
    ExperimentRequest request = basicRequest("hybrid", 2);
    const ExperimentResult result = service.run(request);
    ASSERT_EQ(ExperimentResult::Status::SUCCESS, result.status);
    const ResultAdapter resultAdapter;
    std::ostringstream phase19Json;
    ASSERT_TRUE(resultAdapter.writePhase18Json(result, phase19Json));

    WorkloadParser parser(WorkloadAdapter::resolvePath(kBasicWorkloadFile));
    const Workload referenceWorkload = parser.parse();
    ASSERT_TRUE(parser.succeeded());
    const SchedulabilityAnalyzer schedulability;
    ahs::experiment::JsonExperimentData data;
    data.run.mode = "hybrid";
    data.run.scheduler = "Hybrid";
    data.run.coreCount = 2;
    data.workloadSource = kBasicWorkloadFile;
    data.edfAnalysis =
        schedulability.analyze(referenceWorkload, RealtimePolicy::EDF);
    data.rmAnalysis = schedulability.analyze(
        referenceWorkload, RealtimePolicy::RATE_MONOTONIC);
    HybridScheduler hybrid(referenceWorkload, 2);
    ASSERT_TRUE(hybrid.isValid());
    data.hybridValid = true;
    data.profile = hybrid.getProfile();
    data.decision = hybrid.getDecision();
    ExecutionEngine engine(
        referenceWorkload,
        std::make_unique<HybridScheduler>(referenceWorkload, 2), 2);
    const ExecutionResult referenceResult = engine.run();
    std::ostringstream referenceJson;
    ahs::experiment::writeExperimentJson(referenceJson, referenceWorkload,
                                         referenceResult, data);

    EXPECT_EQ(referenceJson.str(), phase19Json.str());
}

// ---------------------------------------------------------------------------
// Determinism
// ---------------------------------------------------------------------------

TEST(DeterminismTest, IdenticalRequestsProduceIdenticalResults) {
    const ExperimentService service;
    const ExperimentResult first = service.run(basicRequest("phase17", 2));
    const ExperimentResult second = service.run(basicRequest("phase17", 2));
    EXPECT_EQ(signature(first), signature(second));
    EXPECT_EQ(first.workloadSource, second.workloadSource);
    EXPECT_EQ(first.busyTime, second.busyTime);
    EXPECT_EQ(first.completions, second.completions);
    EXPECT_EQ(first.totalMigrations, second.totalMigrations);

    const ResultAdapter resultAdapter;
    std::ostringstream firstJson, secondJson;
    ASSERT_TRUE(resultAdapter.writePhase18Json(first, firstJson));
    ASSERT_TRUE(resultAdapter.writePhase18Json(second, secondJson));
    EXPECT_EQ(firstJson.str(), secondJson.str());
}

// ---------------------------------------------------------------------------
// ResultAdapter (Phase 18 compatibility)
// ---------------------------------------------------------------------------

TEST(ResultAdapterTest, ValidationFailureProducesNoJson) {
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("bogus"));
    const ResultAdapter resultAdapter;
    std::ostringstream out;
    EXPECT_FALSE(resultAdapter.writePhase18Json(result, out));
    EXPECT_EQ("", out.str());
}

TEST(ResultAdapterTest, JsonContainsExecutionReality) {
    const ExperimentService service;
    const ExperimentResult result = service.run(basicRequest("edf"));
    const ResultAdapter resultAdapter;
    std::ostringstream out;
    ASSERT_TRUE(resultAdapter.writePhase18Json(result, out));
    const std::string json = out.str();
    EXPECT_NE(std::string::npos, json.find("\"mode\":\"edf\""));
    EXPECT_NE(std::string::npos, json.find("\"task_count\":3"));
    EXPECT_NE(std::string::npos, json.find("\"skipped\":false"));
    EXPECT_NE(std::string::npos, json.find("\"all_completed\":true"));
    EXPECT_NE(std::string::npos, json.find("\"cpu_busy_time\":" +
                                               std::to_string(result.busyTime)));
}

// ---------------------------------------------------------------------------
// Shipped workload coverage: every example workload runs through the service
// ---------------------------------------------------------------------------

TEST(ShippedWorkloadTest, AllShippedWorkloadsRunUnderService) {
    const char* kShippedWorkloads[] = {
        "examples/workloads/basic_workload.txt",
        "examples/workloads/empty_workload.txt",
        "examples/workloads/balanced_cpu.txt",
        "examples/workloads/imbalanced_cpu.txt",
        "examples/workloads/equal_deadlines.txt",
        "examples/workloads/equal_priorities.txt",
        "examples/workloads/io_heavy.txt",
        "examples/workloads/single_task.txt",
    };
    for (const char* file : kShippedWorkloads) {
        for (const char* scheduler : {"edf", "phase17"}) {
            ExperimentRequest request = basicRequest(scheduler, 2);
            request.workload.file = file;
            const ExperimentService service;
            const ExperimentResult result = service.run(request);
            EXPECT_EQ(ExperimentResult::Status::SUCCESS, result.status)
                << file << " / " << scheduler;
            EXPECT_TRUE(result.executed) << file << " / " << scheduler;
            EXPECT_EQ(2u, result.perCore.size()) << file << " / " << scheduler;
            if (result.allCompleted) {
                EXPECT_GE(result.completions.size(), result.taskCount)
                    << file << " / " << scheduler;
            }
            int sumBusy = 0, sumIdle = 0;
            for (const auto& core : result.perCore) {
                sumBusy += core.busyTime;
                sumIdle += core.idleTime;
            }
            EXPECT_EQ(result.busyTime, sumBusy) << file << " / " << scheduler;
            EXPECT_EQ(result.idleTime, sumIdle) << file << " / " << scheduler;
            EXPECT_EQ(result.totalTime * 2, sumBusy + sumIdle)
                << file << " / " << scheduler;
        }
    }
}