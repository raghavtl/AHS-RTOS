#include <gtest/gtest.h>

#include <optional>
#include <string>

#include "src/api/ApiJson.h"
#include "src/api/RequestMapper.h"
#include "src/application/ExperimentRequest.h"

namespace ahs {
namespace api {
namespace {

    // Builds a valid request document with one task whose body is `inner`.
    static std::string oneTask(const std::string& inner) {
        return "{\"scheduler\":\"fcfs\",\"workload\":{\"tasks\":[{" +
               inner + "}]}}";
    }

    // The Phase 20 reference workload (matches basic_workload.txt).
const char* kReferenceTasks = R"json(
  "tasks": [
    { "id": 1, "arrival": 0, "priority": 2, "deadline": 20, "period": 20,
      "wcet": 11,
      "phases": [ { "type": "CPU", "duration": 8 },
                  { "type": "IO", "duration": 4 },
                  { "type": "CPU", "duration": 3 } ] },
    { "id": 2, "arrival": 5, "priority": 1, "deadline": 15, "period": 15,
      "wcet": 5,
      "phases": [ { "type": "CPU", "duration": 5 } ] },
    { "id": 3, "arrival": 2, "priority": 3, "deadline": 25, "period": 25,
      "wcet": 20,
      "phases": [ { "type": "CPU", "duration": 4 },
                  { "type": "IO", "duration": 6 },
                  { "type": "CPU", "duration": 5 },
                  { "type": "IO", "duration": 2 },
                  { "type": "CPU", "duration": 3 } ] }
  ]
)json";

class RequestMapperTest : public ::testing::Test {
protected:
    // Maps a JSON document; returns the mapped request or fails the test.
    std::optional<ahs::app::ExperimentRequest> mapOk(
        const std::string& document) {
        JsonValue json;
        JsonParseError parseError;
        EXPECT_TRUE(parseJson(document, json, parseError))
            << "request document must parse: " << parseError.message;
        ApiError error;
        RequestMapper mapper;
        const auto mapped = mapper.map(json, error);
        EXPECT_TRUE(mapped.has_value()) << "mapping failed: "
                                        << error.code << " "
                                        << error.message;
        return mapped;
    }

    // Maps a document and expects a specific structured error.
    ApiError mapError(const std::string& document,
                      const std::string& expectedCode,
                      const std::string& expectedField = "") {
        JsonValue json;
        JsonParseError parseError;
        EXPECT_TRUE(parseJson(document, json, parseError))
            << "request document must parse: " << parseError.message;
        ApiError error;
        RequestMapper mapper;
        const auto mapped = mapper.map(json, error);
        EXPECT_FALSE(mapped.has_value()) << "mapping should have failed";
        EXPECT_EQ(expectedCode, error.code);
        EXPECT_EQ(400, error.httpStatus);
        EXPECT_EQ("validation", error.category);
        EXPECT_FALSE(error.message.empty());
        if (!expectedField.empty()) {
            EXPECT_EQ(expectedField, error.field);
        }
        return error;
    }

    static std::string referenceRequest() {
        return std::string("{\"scheduler\":\"phase17\",\"cores\":2,") +
               "\"workload\":{" + kReferenceTasks + "}}";
    }
};

TEST_F(RequestMapperTest, MapsFullReferenceRequest) {
    const auto request = mapOk(referenceRequest());
    ASSERT_TRUE(request.has_value());
    EXPECT_EQ("phase17", request->scheduler);
    EXPECT_EQ(2, request->coreCount);
    EXPECT_FALSE(request->workload.file.has_value());
    ASSERT_EQ(3, request->workload.tasks.size());
    const ahs::app::TaskSpec& first = request->workload.tasks[0];
    EXPECT_EQ(1, first.id);
    EXPECT_EQ(0, first.arrival);
    EXPECT_EQ(2, first.priority);
    EXPECT_EQ(20, first.deadline);
    EXPECT_EQ(20, first.period);
    EXPECT_EQ(11, first.wcet);
    ASSERT_EQ(3, first.phases.size());
    EXPECT_EQ(ahs::PhaseType::CPU, first.phases[0].type);
    EXPECT_EQ(8, first.phases[0].duration);
    EXPECT_EQ(ahs::PhaseType::IO, first.phases[1].type);
    EXPECT_EQ(4, first.phases[1].duration);
    EXPECT_EQ(ahs::PhaseType::CPU, first.phases[2].type);
    EXPECT_EQ(3, first.phases[2].duration);
    EXPECT_EQ(1, request->workload.tasks[1].phases.size());
    EXPECT_EQ(5, request->workload.tasks[2].phases.size());
}

TEST_F(RequestMapperTest, AcceptsEverySupportedScheduler) {
    const char* schedulers[] = {
        "fcfs", "sjf", "priority", "rr", "rr4", "edf",
        "rm", "phase13", "phase14", "phase15",
        "phase16", "phase17", "g-edf", "global-edf",
    };
    for (const char* scheduler : schedulers) {
        const std::string document =
            "{\"scheduler\":\"" + std::string(scheduler) +
            "\",\"workload\":{}}";
        const auto request = mapOk(document);
        ASSERT_TRUE(request.has_value()) << "scheduler: " << scheduler;
        EXPECT_EQ(scheduler, request->scheduler);
    }
}

TEST_F(RequestMapperTest, SchedulerValidation) {
    mapError("{\"workload\":{}}", "missing_scheduler", "scheduler");
    mapError("{\"scheduler\":\"\",\"workload\":{}}", "missing_scheduler",
             "scheduler");
    mapError("{\"scheduler\":\"lol\",\"workload\":{}}",
             "invalid_scheduler", "scheduler");
    mapError("{\"scheduler\":\"SJF\",\"workload\":{}}",
             "invalid_scheduler", "scheduler");
    mapError("{\"scheduler\":5,\"workload\":{}}", "invalid_scheduler",
             "scheduler");
}

TEST_F(RequestMapperTest, WorkloadShapeValidation) {
    mapError("{\"scheduler\":\"fcfs\"}", "missing_workload", "workload");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":[1]}",
             "invalid_workload", "workload");
    mapError(
        "{\"scheduler\":\"fcfs\",\"workload\":{\"file\":\"f.txt\","
        "\"tasks\":[{\"id\":1,\"arrival\":0,\"priority\":0,"
        "\"deadline\":1,\"period\":1}]}}",
        "conflicting_workload_sources", "workload");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{\"file\":\"\"}}",
             "empty_workload_file", "workload.file");
    mapError(
        "{\"scheduler\":\"fcfs\",\"workload\":{\"file\":"
        "\"no_such_file_anywhere.txt\"}}",
        "workload_file_not_found", "workload.file");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{\"file\":5}}",
             "invalid_workload_file", "workload.file");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{\"tasks\":5}}",
             "invalid_tasks", "workload.tasks");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{\"tasks\":[5]}}",
             "invalid_task", "workload.tasks[0]");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{\"unknown\":1}}",
             "unknown_field", "workload.unknown");
}

TEST_F(RequestMapperTest, AcceptsExistingWorkloadFile) {
    const std::string document =
        "{\"scheduler\":\"fcfs\",\"workload\":{\"file\":"
        "\"examples/workloads/basic_workload.txt\"}}";
    const auto request = mapOk(document);
    ASSERT_TRUE(request.has_value());
    EXPECT_EQ("examples/workloads/basic_workload.txt",
              request->workload.file.value_or(""));
    EXPECT_TRUE(request->workload.tasks.empty());
}

TEST_F(RequestMapperTest, EmptyWorkloadIsExplicit) {
    const auto request = mapOk("{\"scheduler\":\"fcfs\",\"workload\":{}}");
    ASSERT_TRUE(request.has_value());
    EXPECT_FALSE(request->workload.file.has_value());
    EXPECT_TRUE(request->workload.tasks.empty());
    const auto tasksOnly =
        mapOk("{\"scheduler\":\"fcfs\",\"workload\":{\"tasks\":[]}}");
    ASSERT_TRUE(tasksOnly.has_value());
    EXPECT_FALSE(tasksOnly->workload.file.has_value());
    EXPECT_TRUE(tasksOnly->workload.tasks.empty());
}

TEST_F(RequestMapperTest, TaskFieldValidation) {
    const std::string fullTask =
        "\"id\":1,\"arrival\":0,\"priority\":0,\"deadline\":1,\"period\":1,"
        "\"phases\":[{\"type\":\"cpu\",\"duration\":1}]";
    mapError(oneTask(""), "invalid_task_id", "workload.tasks[0].id");
    mapError(oneTask("\"id\":-1,\"arrival\":0,\"priority\":0,\"deadline\":1,"
                     "\"period\":1"),
             "invalid_task_id", "workload.tasks[0].id");
    mapError(oneTask("\"id\":\"x\",\"arrival\":0,\"priority\":0,"
                     "\"deadline\":1,\"period\":1"),
             "invalid_task_id", "workload.tasks[0].id");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{\"tasks\":[{" +
                 fullTask + "},{" + fullTask + "}]}}",
             "duplicate_task_id", "workload.tasks[1].id");
    mapError(oneTask("\"id\":1,\"arrival\":-1,\"priority\":0,\"deadline\":1,"
                     "\"period\":1"),
             "invalid_arrival", "workload.tasks[0].arrival");
    mapError(oneTask("\"id\":1,\"arrival\":0,\"priority\":-1,\"deadline\":1,"
                     "\"period\":1"),
             "invalid_priority", "workload.tasks[0].priority");
    mapError(oneTask("\"id\":1,\"arrival\":0,\"priority\":0,\"deadline\":-1,"
                     "\"period\":1"),
             "invalid_deadline", "workload.tasks[0].deadline");
    mapError(oneTask("\"id\":1,\"arrival\":0,\"priority\":0,\"deadline\":1,"
                     "\"period\":-1"),
             "invalid_period", "workload.tasks[0].period");
    mapError(oneTask(fullTask + ",\"wcet\":-1"), "invalid_wcet",
             "workload.tasks[0].wcet");
    mapError(oneTask(fullTask + ",\"color\":\"red\""), "unknown_field",
             "workload.tasks[0].color");
    mapError(oneTask("\"id\":1,\"arrival\":0,\"priority\":0,\"deadline\":1,"
                     "\"period\":1"),
             "invalid_phase", "workload.tasks[0].phases");
    mapError(oneTask("\"id\":1,\"arrival\":0,\"priority\":0,\"deadline\":1,"
                     "\"period\":1,\"phases\":[]"),
             "invalid_phase", "workload.tasks[0].phases");
    // Missing optional field: wcet defaults to 0.
    const auto request = mapOk(oneTask(fullTask));
    ASSERT_TRUE(request.has_value());
    EXPECT_EQ(0, request->workload.tasks[0].wcet);
}

TEST_F(RequestMapperTest, PhaseValidation) {
    const std::string taskWith =
        "\"id\":1,\"arrival\":0,\"priority\":0,\"deadline\":1,\"period\":1,";
    mapError(oneTask(taskWith + "\"phases\":5"), "invalid_phase",
             "workload.tasks[0].phases");
    mapError(oneTask(taskWith + "\"phases\":[5]"), "invalid_phase",
             "workload.tasks[0].phases[0]");
    mapError(oneTask(taskWith + "\"phases\":[{\"duration\":8}]"),
             "invalid_phase", "workload.tasks[0].phases[0].type");
    mapError(oneTask(taskWith + "\"phases\":[{\"type\":5,\"duration\":8}]"),
             "invalid_phase", "workload.tasks[0].phases[0].type");
    mapError(oneTask(taskWith + "\"phases\":[{\"type\":\"gpu\","
                                "\"duration\":8}]"),
             "invalid_phase", "workload.tasks[0].phases[0].type");
    mapError(oneTask(taskWith + "\"phases\":[{\"type\":\"cpu\"}]"),
             "invalid_phase_duration",
             "workload.tasks[0].phases[0].duration");
    mapError(oneTask(taskWith + "\"phases\":[{\"type\":\"cpu\","
                                "\"duration\":0}]"),
             "invalid_phase_duration",
             "workload.tasks[0].phases[0].duration");
    mapError(oneTask(taskWith + "\"phases\":[{\"type\":\"cpu\","
                                "\"duration\":-3}]"),
             "invalid_phase_duration",
             "workload.tasks[0].phases[0].duration");
    mapError(oneTask(taskWith + "\"phases\":[{\"type\":\"cpu\","
                                "\"duration\":8,\"extra\":1}]"),
             "unknown_field", "workload.tasks[0].phases[0].extra");
    // Case-insensitive phase types are all accepted.
    for (const char* type : {"cpu", "CPU", "Cpu", "io", "IO", "Io"}) {
        const auto request =
            mapOk(oneTask(taskWith + "\"phases\":[{\"type\":\"" +
                          std::string(type) + "\",\"duration\":8}]"));
        ASSERT_TRUE(request.has_value()) << "phase type: " << type;
        const auto& phase = request->workload.tasks[0].phases[0];
        if (std::string(type) == "io" || std::string(type) == "IO" ||
            std::string(type) == "Io") {
            EXPECT_EQ(ahs::PhaseType::IO, phase.type);
        } else {
            EXPECT_EQ(ahs::PhaseType::CPU, phase.type);
        }
    }
}

TEST_F(RequestMapperTest, CoresValidation) {
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{},\"cores\":0}",
             "core_count_too_small", "cores");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{},\"cores\":-1}",
             "core_count_too_small", "cores");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{},\"cores\":65}",
             "core_count_too_large", "cores");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{},\"cores\":\"2\"}",
             "invalid_cores", "cores");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{},\"cores\":1.5}",
             "invalid_cores", "cores");
    const auto request =
        mapOk("{\"scheduler\":\"fcfs\",\"workload\":{},\"cores\":64}");
    ASSERT_TRUE(request.has_value());
    EXPECT_EQ(64, request->coreCount);
    const auto defaulted =
        mapOk("{\"scheduler\":\"fcfs\",\"workload\":{}}");
    ASSERT_TRUE(defaulted.has_value());
    EXPECT_EQ(1, defaulted->coreCount);
}

TEST_F(RequestMapperTest, QuantumValidation) {
    const auto withQuantum =
        mapOk("{\"scheduler\":\"rr\",\"workload\":{},\"quantum\":7}");
    ASSERT_TRUE(withQuantum.has_value());
    EXPECT_EQ(7, withQuantum->roundRobinQuantum.value_or(-1));
    mapError("{\"scheduler\":\"rr\",\"workload\":{},\"quantum\":0}",
             "invalid_quantum", "quantum");
    mapError("{\"scheduler\":\"rr\",\"workload\":{},\"quantum\":-2}",
             "invalid_quantum", "quantum");
    mapError("{\"scheduler\":\"rr\",\"workload\":{},\"quantum\":\"5\"}",
             "invalid_quantum", "quantum");
    mapError("{\"scheduler\":\"rr\",\"workload\":{},\"quantum\":1.5}",
             "invalid_quantum", "quantum");
    mapError("{\"scheduler\":\"phase17\",\"workload\":{},\"quantum\":5}",
             "quantum_requires_round_robin", "quantum");
    mapError("{\"scheduler\":\"rr4\",\"workload\":{},\"quantum\":5}",
             "quantum_requires_round_robin", "quantum");
}

TEST_F(RequestMapperTest, MetadataValidation) {
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{},"
             "\"experimentName\":5}",
             "invalid_metadata", "experimentName");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{},"
             "\"description\":5}",
             "invalid_metadata", "description");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{},\"metadata\":5}",
             "invalid_metadata", "metadata");
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{},"
             "\"metadata\":{\"a\":5}}",
             "invalid_metadata", "metadata");
    const auto request =
        mapOk("{\"scheduler\":\"fcfs\",\"workload\":{},"
              "\"experimentName\":\"smoke\",\"description\":\"d\","
              "\"metadata\":{\"a\":\"b\"}}");
    ASSERT_TRUE(request.has_value());
    EXPECT_EQ("smoke", request->experimentName);
    EXPECT_EQ("d", request->description);
    EXPECT_EQ("b", request->metadata.at("a"));
}

TEST_F(RequestMapperTest, UnknownTopLevelFieldsAreRejected) {
    mapError("{\"scheduler\":\"fcfs\",\"workload\":{},\"bogus\":1}",
             "unknown_field", "bogus");
}

TEST_F(RequestMapperTest, FailFastOrderIsDeterministic) {
    // Scheduler violations are reported before workload violations.
    const ApiError error =
        mapError("{\"workload\":{}}", "missing_scheduler");
    EXPECT_EQ("scheduler", error.field);
    // Workload shape is checked before task fields.
    mapError("{\"scheduler\":\"fcfs\",\"workload\":[1]}",
             "invalid_workload");
}

} // namespace
} // namespace api
} // namespace ahs
