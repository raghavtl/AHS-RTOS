#include "DeadlineAnalyzer.h"

namespace ahs {

OverallDeadlineResult DeadlineAnalyzer::analyze(
    const Workload& workload,
    const ExecutionResult& result) const {
    OverallDeadlineResult overall;

    for (const auto& task : workload) {
        if (task.getDeadline() == 0) {
            continue;
        }
        const int id = task.getId();
        const auto completion = result.completionTime(id);

        TaskDeadlineResult taskResult;
        taskResult.taskId = id;
        taskResult.completionTime = completion;
        taskResult.deadline = absoluteDeadline(task);
        taskResult.completed = completion.has_value();
        taskResult.metDeadline =
            taskResult.completed && (*completion <= taskResult.deadline);

        if (!taskResult.metDeadline) {
            ++overall.missedCount;
        }
        overall.taskResults.push_back(taskResult);
    }

    overall.allDeadlinesMet = overall.missedCount == 0;
    return overall;
}

} // namespace ahs
