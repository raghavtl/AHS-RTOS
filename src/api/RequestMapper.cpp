#include "RequestMapper.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <set>
#include <string>
#include <utility>

#include "../application/SchedulerNames.h"
#include "../application/adapters/SchedulerAdapter.h"
#include "../application/adapters/WorkloadAdapter.h"

namespace ahs {
namespace api {

namespace {

constexpr int kMaxInteger = std::numeric_limits<int>::max();

const char* const kTopLevelFields[] = {
    "scheduler", "workload", "cores", "quantum", "roundRobinQuantum",
    "experimentName", "description", "metadata", "seed", "repetition",
};
const char* const kWorkloadFields[] = {"file", "tasks"};
const char* const kTaskFields[] = {
    "id", "arrival", "priority", "deadline", "period", "wcet", "phases",
};
const char* const kPhaseFields[] = {"type", "duration"};

ApiError validationError(std::string code, std::string message,
                         std::string field) {
    return makeApiError(400, std::move(code), "validation",
                        std::move(message), std::move(field));
}

bool hasOnlyFields(const JsonValue& object,
                   const char* const* allowedFields,
                   std::size_t allowedCount,
                   const std::string& prefix,
                   ApiError& error) {
    for (const std::string& key : object.keys()) {
        bool known = false;
        for (std::size_t i = 0; i < allowedCount; ++i) {
            if (key == allowedFields[i]) {
                known = true;
                break;
            }
        }
        if (!known) {
            const std::string field =
                prefix.empty() ? key : prefix + "." + key;
            error = validationError("unknown_field",
                                    "Unknown field '" + field + "'.",
                                    field);
            return false;
        }
    }
    return true;
}

std::string taskPath(std::size_t taskIndex, const std::string& field) {
    return "workload.tasks[" + std::to_string(taskIndex) + "]" +
           (field.empty() ? "" : "." + field);
}

std::string phasePath(std::size_t taskIndex, std::size_t phaseIndex,
                      const std::string& field) {
    return taskPath(taskIndex, "phases[" + std::to_string(phaseIndex) +
                                   "]" +
                                   (field.empty() ? "" : "." + field));
}

bool readIntegerField(const JsonValue& object, const std::string& key,
                      bool required, int minimum, int maximum,
                      const std::string& errorCode,
                      const std::string& fieldLabel,
                      const std::string& fieldPath,
                      int& value, ApiError& error) {
    const JsonValue* node = object.find(key);
    if (node == nullptr) {
        if (!required) {
            return true;
        }
        error = validationError(errorCode, fieldLabel + " is required.",
                                fieldPath);
        return false;
    }

    const auto integer = node->asInteger();
    if (!integer.has_value()) {
        error = validationError(errorCode, fieldLabel + " must be an integer.",
                                fieldPath);
        return false;
    }
    if (*integer < minimum) {
        error = validationError(errorCode,
                                fieldLabel + " must be at least " +
                                    std::to_string(minimum) + ".",
                                fieldPath);
        return false;
    }
    if (*integer > maximum) {
        error = validationError(errorCode,
                                fieldLabel + " must not exceed " +
                                    std::to_string(maximum) + ".",
                                fieldPath);
        return false;
    }

    value = static_cast<int>(*integer);
    return true;
}

bool mapTask(const JsonValue& node, std::size_t taskIndex,
             ahs::app::TaskSpec& task, ApiError& error) {
    if (!node.isObject()) {
        error = validationError("invalid_task", "Task must be an object.",
                                taskPath(taskIndex, ""));
        return false;
    }
    if (!hasOnlyFields(node, kTaskFields, 7, taskPath(taskIndex, ""),
                       error)) {
        return false;
    }

    if (!readIntegerField(node, "id", true, 0, kMaxInteger,
                          "invalid_task_id", "Task ID",
                          taskPath(taskIndex, "id"), task.id, error) ||
        !readIntegerField(node, "arrival", true, 0, kMaxInteger,
                          "invalid_arrival", "Arrival",
                          taskPath(taskIndex, "arrival"), task.arrival,
                          error) ||
        !readIntegerField(node, "priority", true, 0, kMaxInteger,
                          "invalid_priority", "Priority",
                          taskPath(taskIndex, "priority"), task.priority,
                          error) ||
        !readIntegerField(node, "deadline", true, 0, kMaxInteger,
                          "invalid_deadline", "Deadline",
                          taskPath(taskIndex, "deadline"), task.deadline,
                          error) ||
        !readIntegerField(node, "period", true, 0, kMaxInteger,
                          "invalid_period", "Period",
                          taskPath(taskIndex, "period"), task.period,
                          error) ||
        !readIntegerField(node, "wcet", false, 0, kMaxInteger,
                          "invalid_wcet", "WCET",
                          taskPath(taskIndex, "wcet"), task.wcet, error)) {
        return false;
    }

    const JsonValue* phasesNode = node.find("phases");
    if (phasesNode == nullptr || !phasesNode->isArray() ||
        phasesNode->size() == 0) {
        error = validationError(
            "invalid_phase",
            "Each task must define at least one phase as an array.",
            taskPath(taskIndex, "phases"));
        return false;
    }

    for (std::size_t phaseIndex = 0;
         phaseIndex < phasesNode->asArray()->size(); ++phaseIndex) {
        const JsonValue& phaseNode = (*phasesNode->asArray())[phaseIndex];
        const std::string phaseObjectPath =
            phasePath(taskIndex, phaseIndex, "");
        if (!phaseNode.isObject()) {
            error = validationError("invalid_phase",
                                    "A phase must be an object.",
                                    phaseObjectPath);
            return false;
        }
        if (!hasOnlyFields(phaseNode, kPhaseFields, 2, phaseObjectPath,
                           error)) {
            return false;
        }

        const JsonValue* typeNode = phaseNode.find("type");
        const std::string* type = typeNode == nullptr
                                      ? nullptr
                                      : typeNode->asString();
        if (type == nullptr) {
            error = validationError(
                "invalid_phase",
                "Phase type is required and must be a string.",
                phasePath(taskIndex, phaseIndex, "type"));
            return false;
        }

        std::string normalizedType = *type;
        std::transform(normalizedType.begin(), normalizedType.end(),
                       normalizedType.begin(),
                       [](unsigned char character) {
                           return static_cast<char>(
                               std::tolower(character));
                       });

        ahs::app::PhaseSpec phase;
        if (normalizedType == "cpu") {
            phase.type = ahs::PhaseType::CPU;
        } else if (normalizedType == "io") {
            phase.type = ahs::PhaseType::IO;
        } else {
            error = validationError(
                "invalid_phase", "Phase type must be 'cpu' or 'io'.",
                phasePath(taskIndex, phaseIndex, "type"));
            return false;
        }
        if (!readIntegerField(
                phaseNode, "duration", true, 1, kMaxInteger,
                "invalid_phase_duration", "Phase duration",
                phasePath(taskIndex, phaseIndex, "duration"),
                phase.duration, error)) {
            return false;
        }
        task.phases.push_back(phase);
    }

    return true;
}

} // namespace

std::optional<ahs::app::ExperimentRequest> RequestMapper::map(
    const JsonValue& document, ApiError& error) const {
    if (!document.isObject()) {
        error = validationError("invalid_request",
                                "The request body must be a JSON object.",
                                "");
        return std::nullopt;
    }
    if (!hasOnlyFields(document, kTopLevelFields, 10, "", error)) {
        return std::nullopt;
    }

    ahs::app::ExperimentRequest request;

    const JsonValue* schedulerNode = document.find("scheduler");
    if (schedulerNode == nullptr) {
        error = validationError("missing_scheduler",
                                "A scheduler must be specified.",
                                "scheduler");
        return std::nullopt;
    }
    const std::string* scheduler = schedulerNode->asString();
    if (scheduler == nullptr) {
        error = validationError("invalid_scheduler",
                                "The scheduler must be a string.",
                                "scheduler");
        return std::nullopt;
    }
    if (scheduler->empty()) {
        error = validationError("missing_scheduler",
                                "A scheduler must be specified.",
                                "scheduler");
        return std::nullopt;
    }
    if (!ahs::app::parseSchedulerId(*scheduler).has_value()) {
        error = validationError(
            "invalid_scheduler",
            "Unsupported scheduler identifier: " + *scheduler + ".",
            "scheduler");
        return std::nullopt;
    }
    request.scheduler = *scheduler;

    const JsonValue* workloadNode = document.find("workload");
    if (workloadNode == nullptr) {
        error = validationError("missing_workload",
                                "A workload must be specified.",
                                "workload");
        return std::nullopt;
    }
    if (!workloadNode->isObject()) {
        error = validationError("invalid_workload",
                                "The workload must be an object.",
                                "workload");
        return std::nullopt;
    }
    if (!hasOnlyFields(*workloadNode, kWorkloadFields, 2, "workload",
                       error)) {
        return std::nullopt;
    }

    const JsonValue* fileNode = workloadNode->find("file");
    const JsonValue* tasksNode = workloadNode->find("tasks");
    if (fileNode != nullptr && tasksNode != nullptr) {
        error = validationError(
            "conflicting_workload_sources",
            "Specify either a workload file or inline tasks, not both.",
            "workload");
        return std::nullopt;
    }
    if (fileNode != nullptr) {
        const std::string* file = fileNode->asString();
        if (file == nullptr) {
            error = validationError("invalid_workload_file",
                                    "Workload file must be a string path.",
                                    "workload.file");
            return std::nullopt;
        }
        if (file->empty()) {
            error = validationError("empty_workload_file",
                                    "Workload file path must not be empty.",
                                    "workload.file");
            return std::nullopt;
        }
        if (!ahs::app::WorkloadAdapter::fileExists(*file)) {
            error = validationError(
                "workload_file_not_found",
                "Workload file could not be found or opened: " + *file,
                "workload.file");
            return std::nullopt;
        }
        request.workload.file = *file;
    } else if (tasksNode != nullptr) {
        const auto* tasks = tasksNode->asArray();
        if (tasks == nullptr) {
            error = validationError("invalid_tasks",
                                    "Workload tasks must be an array.",
                                    "workload.tasks");
            return std::nullopt;
        }
        if (tasks->size() > 1000) {
            error = validationError(
                "too_many_tasks",
                "Task count exceeds the maximum limit of 1000.",
                "workload.tasks");
            return std::nullopt;
        }

        std::set<int> taskIds;
        for (std::size_t index = 0; index < tasks->size(); ++index) {
            ahs::app::TaskSpec task;
            if (!mapTask((*tasks)[index], index, task, error)) {
                return std::nullopt;
            }
            if (!taskIds.insert(task.id).second) {
                error = validationError(
                    "duplicate_task_id",
                    "Duplicate task ID found: " + std::to_string(task.id) +
                        ".",
                    taskPath(index, "id"));
                return std::nullopt;
            }
            request.workload.tasks.push_back(std::move(task));
        }
    }

    const JsonValue* coresNode = document.find("cores");
    if (coresNode != nullptr) {
        const auto cores = coresNode->asInteger();
        if (!cores.has_value()) {
            error = validationError("invalid_cores",
                                    "Core count must be an integer.",
                                    "cores");
            return std::nullopt;
        }
        if (*cores < 1) {
            error = validationError("core_count_too_small",
                                    "Core count must be at least 1.",
                                    "cores");
            return std::nullopt;
        }
        if (*cores > 64) {
            error = validationError("core_count_too_large",
                                    "Core count must not exceed 64.",
                                    "cores");
            return std::nullopt;
        }
        request.coreCount = static_cast<std::size_t>(*cores);
    }

    const JsonValue* quantumNode = document.find("quantum");
    const JsonValue* rrQuantumNode = document.find("roundRobinQuantum");
    if (quantumNode != nullptr && rrQuantumNode != nullptr) {
        error = validationError("conflicting_quantum",
                                "Specify only one quantum field.",
                                "quantum");
        return std::nullopt;
    }
    if (quantumNode != nullptr || rrQuantumNode != nullptr) {
        const JsonValue* value =
            quantumNode != nullptr ? quantumNode : rrQuantumNode;
        const std::string field =
            quantumNode != nullptr ? "quantum" : "roundRobinQuantum";
        const auto quantum = value->asInteger();
        if (!quantum.has_value() || *quantum < 1 ||
            *quantum > kMaxInteger) {
            error = validationError(
                "invalid_quantum",
                "Round Robin quantum must be a positive integer.", field);
            return std::nullopt;
        }
        if (request.scheduler != "rr") {
            error = validationError(
                "quantum_requires_round_robin",
                "Quantum is only supported for Round Robin schedulers.",
                field);
            return std::nullopt;
        }
        request.roundRobinQuantum = static_cast<int>(*quantum);
    }

    for (const std::string& field : {"experimentName", "description"}) {
        const JsonValue* value = document.find(field);
        if (value == nullptr) {
            continue;
        }
        const std::string* text = value->asString();
        if (text == nullptr) {
            error = validationError("invalid_metadata",
                                    "'" + field + "' must be a string.",
                                    field);
            return std::nullopt;
        }
        if (field == "experimentName") {
            request.experimentName = *text;
        } else {
            request.description = *text;
        }
    }

    const JsonValue* metadataNode = document.find("metadata");
    if (metadataNode != nullptr) {
        if (!metadataNode->isObject()) {
            error = validationError("invalid_metadata",
                                    "'metadata' must be an object.",
                                    "metadata");
            return std::nullopt;
        }
        for (const std::string& key : metadataNode->keys()) {
            const std::string* value = metadataNode->find(key)->asString();
            if (value == nullptr) {
                error = validationError(
                    "invalid_metadata",
                    "Metadata values must be strings.", "metadata");
                return std::nullopt;
            }
            request.metadata.emplace(key, *value);
        }
    }

    const JsonValue* seedNode = document.find("seed");
    if (seedNode != nullptr) {
        const auto seed = seedNode->asInteger();
        if (!seed.has_value() ||
            *seed < std::numeric_limits<int>::min() ||
            *seed > kMaxInteger) {
            error = validationError("invalid_seed",
                                    "Seed must be an integer.",
                                    "seed");
            return std::nullopt;
        }
        request.seed = static_cast<int>(*seed);
    }

    const JsonValue* repetitionNode = document.find("repetition");
    if (repetitionNode != nullptr) {
        const auto repetition = repetitionNode->asInteger();
        if (!repetition.has_value() || *repetition < 0 ||
            *repetition > kMaxInteger) {
            error = validationError(
                "invalid_repetition",
                "Repetition must be a non-negative integer.", "repetition");
            return std::nullopt;
        }
        request.repetition = static_cast<int>(*repetition);
    }

    return request;
}

} // namespace api
} // namespace ahs
