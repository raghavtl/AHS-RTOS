#include "ExperimentValidator.h"

#include <set>

#include "adapters/SchedulerAdapter.h"
#include "../execution/ExecutionEngine.h"

namespace ahs {
namespace app {

namespace {

bool isSchedulerSupported(const std::string& name) {
    return parseSchedulerId(name).has_value();
}

} // namespace

void ExperimentValidator::validateTasks(const std::vector<TaskSpec>& tasks,
                                        ValidationReport& report) const {
    std::set<int> ids;
    for (const TaskSpec& task : tasks) {
        const std::string fieldPrefix = "workload.tasks";
        if (task.id < 0) {
            report.errors.push_back(makeError(
                ErrorCategory::Validation, "invalid_task_id",
                "Task ID must be non-negative.", fieldPrefix, task.id));
        } else if (!ids.insert(task.id).second) {
            report.errors.push_back(makeError(
                ErrorCategory::Validation, "duplicate_task_id",
                "Duplicate task ID.", fieldPrefix, task.id));
        }
        if (task.arrival < 0) {
            report.errors.push_back(makeError(
                ErrorCategory::Validation, "invalid_arrival",
                "Arrival must be non-negative.", fieldPrefix + ".arrival",
                task.id));
        }
        if (task.priority < 0) {
            report.errors.push_back(makeError(
                ErrorCategory::Validation, "invalid_priority",
                "Priority must be non-negative.", fieldPrefix + ".priority",
                task.id));
        }
        if (task.deadline < 0) {
            report.errors.push_back(makeError(
                ErrorCategory::Validation, "invalid_deadline",
                "Deadline must be non-negative.", fieldPrefix + ".deadline",
                task.id));
        }
        if (task.period < 0) {
            report.errors.push_back(makeError(
                ErrorCategory::Validation, "invalid_period",
                "Period must be non-negative.", fieldPrefix + ".period",
                task.id));
        }
        if (task.wcet < 0) {
            report.errors.push_back(makeError(
                ErrorCategory::Validation, "invalid_wcet",
                "WCET must be non-negative.", fieldPrefix + ".wcet",
                task.id));
        }
        if (task.criticality != TaskCriticality::UNSPECIFIED && task.deadline <= 0) {
            report.errors.push_back(makeError(
                ErrorCategory::Validation, "criticality_requires_deadline",
                "Hard and soft criticality require a positive deadline.",
                fieldPrefix + ".criticality", task.id));
        }
        for (std::size_t index = 0; index < task.phases.size(); ++index) {
            const PhaseSpec& phase = task.phases[index];
            if (phase.duration <= 0) {
                report.errors.push_back(makeError(
                    ErrorCategory::Validation, "invalid_phase_duration",
                    "Phase duration must be positive.",
                    fieldPrefix + ".phases[" + std::to_string(index) + "]",
                    task.id));
            }
        }
    }
}

ValidationReport ExperimentValidator::validate(
    const ExperimentRequest& request) const {
    ValidationReport report;

    if (request.scheduler.empty()) {
        report.errors.push_back(makeError(
            ErrorCategory::Validation, "missing_scheduler",
            "A scheduler must be specified.", "scheduler"));
    } else if (!isSchedulerSupported(request.scheduler)) {
        report.errors.push_back(makeError(
            ErrorCategory::Validation, "invalid_scheduler",
            "Unknown or non-public scheduler '" + request.scheduler +
                "'. Public schedulers: fcfs, sjf, priority, rr, rr4, edf, "
                "rm.",
            "scheduler", std::nullopt, request.scheduler));
    }

    if (request.coreCount < 1) {
        report.errors.push_back(makeError(
            ErrorCategory::Validation, "core_count_too_small",
            "Core count must be at least 1.", "coreCount"));
    } else if (request.coreCount > ahs::kMaxSimulatedCores) {
        report.errors.push_back(makeError(
            ErrorCategory::Validation, "core_count_too_large",
            "Core count must not exceed " +
                std::to_string(ahs::kMaxSimulatedCores) + ".",
            "coreCount"));
    }

    if (request.workload.file.has_value() &&
        !request.workload.tasks.empty()) {
        report.errors.push_back(makeError(
            ErrorCategory::Validation, "conflicting_workload_sources",
            "Specify either a workload file or inline tasks, not both.",
            "workload"));
    }
    if (request.workload.file.has_value()) {
        if (request.workload.file->empty()) {
            report.errors.push_back(makeError(
                ErrorCategory::Validation, "empty_workload_file",
                "The workload file path must not be empty.",
                "workload.file"));
        } else if (!WorkloadAdapter::fileExists(*request.workload.file)) {
            report.errors.push_back(makeError(
                ErrorCategory::Validation, "workload_file_not_found",
                "Workload file not found: '" + *request.workload.file + "'.",
                "workload.file"));
        }
    }

    validateTasks(request.workload.tasks, report);

    if (request.roundRobinQuantum.has_value()) {
        if (request.scheduler != "rr") {
            report.errors.push_back(makeError(
                ErrorCategory::Validation,
                "quantum_requires_round_robin",
                "roundRobinQuantum is only valid with the 'rr' scheduler.",
                "roundRobinQuantum"));
        } else if (*request.roundRobinQuantum < 1) {
            report.errors.push_back(makeError(
                ErrorCategory::Validation, "invalid_quantum",
                "roundRobinQuantum must be positive.", "roundRobinQuantum"));
        }
    }

    report.valid = report.errors.empty();
    return report;
}

} // namespace app
} // namespace ahs