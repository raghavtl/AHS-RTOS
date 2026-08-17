#pragma once

#include <optional>
#include <string>

namespace ahs {
namespace app {

/*
 * Phase 19 structured error model.
 *
 * Errors produced at the application boundary are always categorized and
 * carry a stable machine-readable code. Engine-internal exception text is
 * never passed through verbatim; it is summarized into the message with the
 * original detail preserved in `context`.
 */
enum class ErrorCategory {
    Validation,
    Workload,
    Configuration,
    Scheduler,
    Analysis,
    Execution,
    Internal,
};

[[nodiscard]] inline const char* errorCategoryName(ErrorCategory category) {
    switch (category) {
        case ErrorCategory::Validation: return "validation";
        case ErrorCategory::Workload: return "workload";
        case ErrorCategory::Configuration: return "configuration";
        case ErrorCategory::Scheduler: return "scheduler";
        case ErrorCategory::Analysis: return "analysis";
        case ErrorCategory::Execution: return "execution";
        case ErrorCategory::Internal: return "internal";
    }
    return "internal";
}

struct ExperimentError {
    ErrorCategory category = ErrorCategory::Internal;
    // Stable machine-readable identifier, e.g. "invalid_scheduler".
    std::string code;
    std::string message;
    // Request field the error is attached to ("" when not field-specific).
    std::string field;
    // Task id the error is attached to (nullopt when not task-specific).
    std::optional<int> taskId;
    // Scheduler id involved, when relevant.
    std::string scheduler;
    // Additional diagnostic detail (no engine exception text by default).
    std::string context;
};

// Convenience builder: category + code + message, all detail optional.
[[nodiscard]] inline ExperimentError makeError(
    ErrorCategory category,
    std::string code,
    std::string message,
    std::string field = "",
    std::optional<int> taskId = std::nullopt,
    std::string scheduler = "",
    std::string context = "") {
    ExperimentError error;
    error.category = category;
    error.code = std::move(code);
    error.message = std::move(message);
    error.field = std::move(field);
    error.taskId = taskId;
    error.scheduler = std::move(scheduler);
    error.context = std::move(context);
    return error;
}

} // namespace app
} // namespace ahs