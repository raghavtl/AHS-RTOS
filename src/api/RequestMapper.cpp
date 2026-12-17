#include "RequestMapper.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../application/adapters/SchedulerAdapter.h"
#include "../application/adapters/WorkloadAdapter.h"
#include "../application/SchedulerNames.h"
#include "../execution/ExecutionEngine.h"

namespace ahs {
namespace api {

namespace {

constexpr int kFieldMax = std::numeric_limits<int>::max();

const char* kTopLevelFields[] = {
    "scheduler", "workload", "cores", "quantum",
    "experimentName", "description", "metadata",
    "seed", "repetition",
};
const char* kWorkloadFields[] = {"file", "tasks"};
const char* kTaskFields[] = {"id",  "arrival", "priority", "deadline",
                             "period", "wcet",   "phases", "criticality"};
const char* kPhaseFields[] = {"type", "duration"};

bool isKnownField(const std::string& key, const char* const* fields,
                  std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        if (key == fields[i]) {
            return true;
        }
    }
    return false;
}

ApiError unknownField(std::string field) {
    return makeApiError(400, "unknown_field", "validation",
                        "Unknown field '" + field + "'.", field);
}

bool hasUnknownKeyPrefixed(const JsonValue& object,
                           const char* const* fields, std::size_t count,
                           const std::string& prefix, ApiError& error) {
    for (const std::string& key : object.keys()) {
        if (!isKnownField(key, fields, count)) {
            error = unknownField(
                prefix.empty() ? key : prefix + "." + key);
            return true;
        }
    }
    return false;
}

bool hasUnknownKey(const JsonValue& object, const char* const* fields,
                   std::size_t count, ApiError& error) {
    return hasUnknownKeyPrefixed(object, fields, count, "", error);
}

std::string taskFieldPath(std::size_t index, const std::string& field) {
    return "workload.tasks[" + std::to_string(index) + "]" +
           (field.empty() ? "" : "." + field);
}

std::string phaseFieldPath(std::size_t taskIndex,
                           std::size_t phaseIndex,
                           const std::string& field) {
    return taskFieldPath(taskIndex, "phases[" + std::to_string(phaseIndex) +
                                        "]" +
                                        (field.empty() ? "" : "." + field));
}

/*
 * Reads one integer field of one task. Deterministic error mapping:
 * missing-required, wrong-type, below-min, above-max messages are produced
 * in that order.
 */
bool readIntField(const JsonValue& object, const std::string& key,
                  bool required, int lo, int hi, const std::string& code,
                  const std::string& label, const std::string& fieldPath,
                  const std::string& belowMessage,
                  const std::string& aboveMessage, int& out,
                  ApiError& error) {
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        if (!required) {
            return true;
        }
        error = makeApiError(400, code, "validation",
                             label + " is required.", fieldPath);
        return false;
    }
    const auto integer = value->asInteger();
    if (!integer.has_value()) {
        error = makeApiError(400, code, "validation",
                             label + " must be an integer.", fieldPath);
        return false;
    }
    if (*integer < lo) {
        error = makeApiError(400, code, "validation", belowMessage,
                             fieldPath);
        return false;
    }
    if (*integer > hi) {
        error = makeApiError(400, code, "validation", aboveMessage,
                             fieldPath);
        return false;
    }
    out = static_cast<int>(*integer);
    return true;
}

bool mapTask(const JsonValue& task, std::size_t index,
             ahs::app::TaskSpec& out, ApiError& error) {
    if (!task.isObject()) {
        error = makeApiError(
            400, "invalid_task", "validation",
            "Task must be an object.", taskFieldPath(index, ""));
        return false;
    }
    if (hasUnknownKeyPrefixed(task, kTaskFields, std::size(kTaskFields),
                              taskFieldPath(index, ""), error)) {
        return false;
    }
    if (!readIntField(task, "id", true, 0, kFieldMax, "invalid_task_id",
                      "Task ID", taskFieldPath(index, "id"),
                      "Task ID must be non-negative.",
                      "Task ID is too large.", out.id, error)) {
        return false;
    }
    if (!readIntField(task, "arrival", true, 0, kFieldMax,
                      "invalid_arrival", "Arrival",
                      taskFieldPath(index, "arrival"),
                      "Arrival must be non-negative.",
                      "Arrival is too large.", out.arrival, error)) {
        return false;
    }
    if (!readIntField(task, "priority", true, 0, kFieldMax,
                      "invalid_priority", "Priority",
                      taskFieldPath(index, "priority"),
                      "Priority must be non-negative.",
                      "Priority is too large.", out.priority, error)) {
        return false;
    }
    if (!readIntField(task, "deadline", true, 0, kFieldMax,
                      "invalid_deadline", "Deadline",
                      taskFieldPath(index, "deadline"),
                      "Deadline must be non-negative.",
                      "Deadline is too large.", out.deadline, error)) {
        return false;
    }
    if (!readIntField(task, "period", true, 0, kFieldMax, "invalid_period",
                      "Period", taskFieldPath(index, "period"),
                      "Period must be non-negative.",
                      "Period is too large.", out.period, error)) {
        return false;
    }
    if (const auto* value = task.find("criticality")) {
        const auto* text = value->asString();
        const auto criticality = text ? ahs::parseTaskCriticality(*text) : std::nullopt;
        if (!criticality || (*criticality != ahs::TaskCriticality::UNSPECIFIED && out.deadline <= 0)) {
            error = makeApiError(400, "invalid_criticality", "validation",
                "Use unspecified, soft, or hard. Soft and hard require a positive deadline.",
                taskFieldPath(index, "criticality"));
            return false;
        }
        out.criticality = *criticality;
    }
    if (!readIntField(task, "wcet", false, 0, kFieldMax, "invalid_wcet",
                      "WCET", taskFieldPath(index, "wcet"),
                      "WCET must be non-negative.",
                      "WCET is too large.", out.wcet, error)) {
        return false;
    }

    const JsonValue* phases = task.find("phases");
    if (phases == nullptr) {
        error = makeApiError(400, "invalid_phase", "validation",
                             "Each task must define at least one phase.",
                             taskFieldPath(index, "phases"));
        return false;
    }
    const auto* phaseList = phases->asArray();
    if (phaseList == nullptr) {
        error = makeApiError(400, "invalid_phase", "validation",
                             "The phases field must be an array.",
                             taskFieldPath(index, "phases"));
        return false;
    }
    if (phaseList->empty()) {
        error = makeApiError(400, "invalid_phase", "validation",
                             "Each task must define at least one phase.",
                             taskFieldPath(index, "phases"));
        return false;
    }
    for (std::size_t p = 0; p < phaseList->size(); ++p) {
        const JsonValue& phase = (*phaseList)[p];
        const std::string phasePath = phaseFieldPath(index, p, "");
        if (!phase.isObject()) {
            error = makeApiError(400, "invalid_phase", "validation",
                                 "A phase must be an object.", phasePath);
            return false;
        }
        if (hasUnknownKeyPrefixed(phase, kPhaseFields, 2, phasePath,
                                  error)) {
            return false;
        }
        ahs::app::PhaseSpec phaseSpec;
        const JsonValue* type = phase.find("type");
        if (type == nullptr) {
            error = makeApiError(400, "invalid_phase", "validation",
                                 "Phase type is required.",
                                 phaseFieldPath(index, p, "type"));
            return false;
        }
        const std::string* typeName = type->asString();
        if (typeName == nullptr) {
            error = makeApiError(400, "invalid_phase", "validation",
                                 "The phase type must be a string.",
                                 phaseFieldPath(index, p, "type"));
            return false;
        }
        std::string normalized = *typeName;
        std::transform(normalized.begin(), normalized.end(),
                       normalized.begin(),
                       [](unsigned char c) {
                           return static_cast<char>(std::tolower(c));
                       });
        if (normalized == "cpu") {
            phaseSpec.type = ahs::PhaseType::CPU;
        } else if (normalized == "io") {
            phaseSpec.type = ahs::PhaseType::IO;
        } else {
            error = makeApiError(
                400, "invalid_phase", "validation",
                "The phase type must be 'cpu' or 'io'.",
                phaseFieldPath(index, p, "type"));
            return false;
        }
        if (!readIntField(phase, "duration", true, 1, kFieldMax,
                          "invalid_phase_duration", "Phase duration",
                          phaseFieldPath(index, p, "duration"),
                          "Phase duration must be positive.",
                          "Phase duration is too large.",
                          phaseSpec.duration, error)) {
            return false;
        }
        out.phases.push_back(phaseSpec);
    }
    return true;
}

} // namespace

std::optional<ahs::app::ExperimentRequest> RequestMapper::map(
    const JsonValue& document, ApiError& error) const {
    if (!document.isObject()) {
        error = makeApiError(400, "invalid_request", "validation",
                             "The request body must be a JSON object.", "");
        return std::nullopt;
    }

    // ------------------------------------------------------------------
    // Top-level shape
    // ------------------------------------------------------------------
    if (hasUnknownKey(document, kTopLevelFields, 9, error)) {
        return std::nullopt;
    }

    // ------------------------------------------------------------------
    // Scheduler (required, one of the supported identifiers)
    // ------------------------------------------------------------------
    const JsonValue* schedulerValue = document.find("scheduler");
    if (schedulerValue == nullptr) {
        error = makeApiError(400, "missing_scheduler", "validation",
                             "A scheduler must be specified.", "scheduler");
        return std::nullopt;
    }
    const std::string* schedulerName = schedulerValue->asString();
    if (schedulerName == nullptr) {
        error = makeApiError(400, "invalid_scheduler", "validation",
                             "The scheduler must be a string.", "scheduler");
        return std::nullopt;
    }
    if (schedulerName->empty()) {
        error = makeApiError(400, "missing_scheduler", "validation",
                             "A scheduler must be specified.", "scheduler");
        return std::nullopt;
    }
    if (!ahs::app::parseSchedulerId(*schedulerName).has_value()) {
        std::string supported;
        const std::vector<ahs::app::SchedulerDescriptor> catalog =
            ahs::app::publicSchedulers();
        for (std::size_t i = 0; i < catalog.size(); ++i) {
            if (i > 0) {
                supported += ", ";
            }
            supported += catalog[i].id;
        }
        error = makeApiError(
            400, "invalid_scheduler", "validation",
            "Unknown scheduler '" + *schedulerName +
                "'. Supported schedulers: " + supported + ".",
            "scheduler");
        return std::nullopt;
    }

    // ------------------------------------------------------------------
    // Workload (required object: file XOR tasks)
    // ------------------------------------------------------------------
    const JsonValue* workloadValue = document.find("workload");
    if (workloadValue == nullptr) {
        error = makeApiError(400, "missing_workload", "validation",
                             "A workload must be specified.", "workload");
        return std::nullopt;
    }
    if (!workloadValue->isObject()) {
        error = makeApiError(400, "invalid_workload", "validation",
                             "The workload must be an object.", "workload");
        return std::nullopt;
    }
    if (hasUnknownKeyPrefixed(*workloadValue, kWorkloadFields, 2,
                              "workload", error)) {
        return std::nullopt;
    }

    std::optional<std::string> workloadFile;
    const JsonValue* fileValue = workloadValue->find("file");
    if (fileValue != nullptr) {
        const std::string* file = fileValue->asString();
        if (file == nullptr) {
            error = makeApiError(400, "invalid_workload_file", "validation",
                                 "The workload file must be a string.",
                                 "workload.file");
            return std::nullopt;
        }
        if (file->empty()) {
            error = makeApiError(400, "empty_workload_file", "validation",
                                 "The workload file path must not be empty.",
                                 "workload.file");
            return std::nullopt;
        }
        if (file->find("..") != std::string::npos) {
            error = makeApiError(400, "path_traversal", "security",
                                 "Workload file path must not contain '..'.",
                                 "workload.file");
            return std::nullopt;
        }
        if (!file->empty() && ((*file)[0] == '/' || (*file)[0] == '\\')) {
            error = makeApiError(400, "absolute_path", "security",
                                 "Workload file path must not be absolute.",
                                 "workload.file");
            return std::nullopt;
        }
#ifdef _WIN32
        if (file->size() >= 2 && (*file)[1] == ':') {
            error = makeApiError(400, "absolute_path", "security",
                                 "Workload file path must not be absolute.",
                                 "workload.file");
            return std::nullopt;
        }
#endif
        workloadFile = *file;
    }

    std::vector<ahs::app::TaskSpec> tasks;
    const JsonValue* tasksValue = workloadValue->find("tasks");
    if (tasksValue != nullptr) {
        const auto* taskList = tasksValue->asArray();
        if (taskList == nullptr) {
            error = makeApiError(400, "invalid_tasks", "validation",
                                 "The tasks field must be an array.",
                                 "workload.tasks");
            return std::nullopt;
        }
        if (workloadFile.has_value() && !taskList->empty()) {
            error = makeApiError(
                400, "conflicting_workload_sources", "validation",
                "Specify either a workload file or inline tasks, not both.",
                "workload");
            return std::nullopt;
        }
        if (taskList->size() > 1000) {
            error = makeApiError(
                400, "too_many_tasks", "validation",
                "Inline task count must not exceed 1000.",
                "workload.tasks");
            return std::nullopt;
        }
        for (std::size_t i = 0; i < taskList->size(); ++i) {
            ahs::app::TaskSpec task;
            if (!mapTask((*taskList)[i], i, task, error)) {
                return std::nullopt;
            }
            tasks.push_back(std::move(task));
        }
    }

    if (workloadFile.has_value() &&
        !ahs::app::WorkloadAdapter::fileExists(*workloadFile)) {
        error = makeApiError(
            400, "workload_file_not_found", "validation",
            "Workload file not found: '" + *workloadFile + "'.",
            "workload.file");
        return std::nullopt;
    }

    std::set<int> taskIds;
    for (std::size_t i = 0; i < tasks.size(); ++i) {
        if (!taskIds.insert(tasks[i].id).second) {
            error = makeApiError(400, "duplicate_task_id", "validation",
                                 "Duplicate task ID.",
                                 taskFieldPath(i, "id"));
            return std::nullopt;
        }
    }

    // ------------------------------------------------------------------
    // Cores (optional, 1..64)
    // ------------------------------------------------------------------
    std::size_t coreCount = 1;
    const JsonValue* coresValue = document.find("cores");
    if (coresValue != nullptr) {
        const auto cores = coresValue->asInteger();
        if (!cores.has_value()) {
            error = makeApiError(400, "invalid_cores", "validation",
                                 "Core count must be an integer.", "cores");
            return std::nullopt;
        }
        if (*cores < 1) {
            error = makeApiError(400, "core_count_too_small", "validation",
                                 "Core count must be at least 1.", "cores");
            return std::nullopt;
        }
        if (*cores > ahs::kMaxSimulatedCores) {
            error = makeApiError(
                400, "core_count_too_large", "validation",
                "Core count must not exceed " +
                    std::to_string(ahs::kMaxSimulatedCores) + ".",
                "cores");
            return std::nullopt;
        }
        coreCount = static_cast<std::size_t>(*cores);
    }

    // ------------------------------------------------------------------
    // Quantum (optional, positive, only with the 'rr' scheduler)
    // ------------------------------------------------------------------
    std::optional<int> quantum;
    const JsonValue* quantumValue = document.find("quantum");
    if (quantumValue != nullptr) {
        if (*schedulerName != "rr") {
            error = makeApiError(
                400, "quantum_requires_round_robin", "validation",
                "The quantum is only valid with the 'rr' scheduler.",
                "quantum");
            return std::nullopt;
        }
        const auto quantumNumber = quantumValue->asInteger();
        if (!quantumNumber.has_value()) {
            error = makeApiError(400, "invalid_quantum", "validation",
                                 "The quantum must be an integer.",
                                 "quantum");
            return std::nullopt;
        }
        if (*quantumNumber < 1) {
            error = makeApiError(400, "invalid_quantum", "validation",
                                 "The quantum must be positive.", "quantum");
            return std::nullopt;
        }
        if (*quantumNumber > kFieldMax) {
            error = makeApiError(400, "invalid_quantum", "validation",
                                 "The quantum is too large.", "quantum");
            return std::nullopt;
        }
        quantum = static_cast<int>(*quantumNumber);
    }

    // ------------------------------------------------------------------
    // Metadata (optional, ignored by execution)
    // ------------------------------------------------------------------
    ahs::app::ExperimentRequest request;
    const JsonValue* nameValue = document.find("experimentName");
    if (nameValue != nullptr) {
        const std::string* name = nameValue->asString();
        if (name == nullptr) {
            error = makeApiError(
                400, "invalid_metadata", "validation",
                "The experimentName field must be a string.",
                "experimentName");
            return std::nullopt;
        }
        request.experimentName = *name;
    }
    const JsonValue* descriptionValue = document.find("description");
    if (descriptionValue != nullptr) {
        const std::string* description = descriptionValue->asString();
        if (description == nullptr) {
            error = makeApiError(400, "invalid_metadata", "validation",
                                 "The description field must be a string.",
                                 "description");
            return std::nullopt;
        }
        request.description = *description;
    }
    const JsonValue* metadataValue = document.find("metadata");
    if (metadataValue != nullptr) {
        const auto* metadata = metadataValue->asObject();
        if (metadata == nullptr) {
            error = makeApiError(400, "invalid_metadata", "validation",
                                 "The metadata field must be an object.",
                                 "metadata");
            return std::nullopt;
        }
        for (const auto& entry : *metadata) {
            if (entry.second.asString() == nullptr) {
                error = makeApiError(
                    400, "invalid_metadata", "validation",
                    "Metadata values must be strings.", "metadata");
                return std::nullopt;
            }
            request.metadata[entry.first] = *entry.second.asString();
        }
    }

    // Phase 24: optional seed/repetition for reproducibility
    const JsonValue* seedValue = document.find("seed");
    if (seedValue != nullptr) {
        const auto s = seedValue->asInteger();
        if (!s.has_value()) {
            error = makeApiError(400, "invalid_seed", "validation",
                                 "Seed must be an integer.", "seed");
            return std::nullopt;
        }
        request.seed = static_cast<int>(*s);
    }
    const JsonValue* repValue = document.find("repetition");
    if (repValue != nullptr) {
        const auto r = repValue->asInteger();
        if (!r.has_value()) {
            error = makeApiError(400, "invalid_repetition", "validation",
                                 "Repetition must be an integer.", "repetition");
            return std::nullopt;
        }
        if (*r < 1) {
            error = makeApiError(400, "invalid_repetition", "validation",
                                 "Repetition must be at least 1.", "repetition");
            return std::nullopt;
        }
        request.repetition = static_cast<int>(*r);
    }

    // ------------------------------------------------------------------
    // Assemble
    // ------------------------------------------------------------------
    request.scheduler = *schedulerName;
    request.coreCount = coreCount;
    request.roundRobinQuantum = quantum;
    request.workload.file = workloadFile;
    request.workload.tasks = std::move(tasks);
    return request;
}

} // namespace api
} // namespace ahs