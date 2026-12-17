#pragma once

#include <optional>

#include "../workload/Workload.h"
#include "WorkloadClassification.h"

namespace ahs {

/*
 * WorkloadClassifier
 *
 * Responsibility: inspect a Workload's actual tasks (phases, deadline,
 * period, priority, WCET) and produce a structured WorkloadClassification.
 *
 * The classifier never makes scheduling decisions and never executes
 * anything. It validates every task first; an invalid task invalidates the
 * whole classification with a deterministic reason.
 *
 * Classification thresholds are centralized in WorkloadClassification.h and
 * may be overridden per instance for experiments. Both thresholds are
 * validated by the constructor.
 */
class WorkloadClassifier {
public:
    WorkloadClassifier(double cpuBoundRatio = kCpuBoundRatio,
                       double ioBoundRatio = kIoBoundRatio);

    [[nodiscard]] WorkloadClassification classify(const Workload& workload,
                                                  std::size_t cores = 1) const;

private:
    double cpuBoundRatio_;
    double ioBoundRatio_;

    // Classifies a CPU/I/O aggregate into a ComputeMix and, when the ratio is
    // defined (I/O work present), writes it into ratioOut.
    [[nodiscard]] ComputeMix computeMixFor(
        long long cpu,
        long long io,
        std::optional<double>& ratioOut) const;
};

} // namespace ahs
