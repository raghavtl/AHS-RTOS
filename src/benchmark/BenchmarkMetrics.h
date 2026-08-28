#pragma once
#include "BenchmarkResult.h"
#include "../application/ExperimentResult.h"

namespace ahs {
namespace benchmark {

// Extract authoritative metrics from ExperimentResult into BenchmarkMetrics
BenchmarkMetrics extractMetrics(const ahs::app::ExperimentResult& result);
// Derived metrics are computed only from authoritative values
void computeDerived(BenchmarkMetrics& metrics, int taskCount);

} // namespace benchmark
} // namespace ahs
