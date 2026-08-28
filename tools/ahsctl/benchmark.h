#pragma once
#include <string>
#include <vector>
#include <map>
#include "util.h"

namespace ctl {
namespace benchmark {

// Dispatch benchmark subcommands; args is tokens after "benchmark"
int handleBenchmark(const Config& config, const std::vector<std::string>& args);

std::string benchmarkUsage();

} // namespace benchmark
} // namespace ctl
