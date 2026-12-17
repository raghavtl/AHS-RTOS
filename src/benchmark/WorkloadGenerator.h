#pragma once
#include <string>
#include <vector>
#include <random>
#include "../core/Task.h"

namespace ahs {
namespace benchmark {

struct GenConfig {
    int taskCount = 5;
    int totalCpu = 60;
    double ioFraction = 0.0; // [0,1)
    bool realTime = false;
    double utilization = 0.6;
    bool staggered = false;
    bool bursty = false;
    bool multicoreImbalanced = false;
    bool deadlineSensitive = false;
    bool mixed = false;
    int seed = 42;
};

struct GeneratedTask {
    int id = 0;
    int arrival = 0;
    int priority = 0;
    int deadline = 0;
    int period = 0;
    int wcet = 0;
    std::vector<std::pair<PhaseType,int>> phases;
    int cpuDemand() const;
    int ioDemand() const;
    double utilization() const;
};

struct WorkloadMetadata {
    int cpuDemand = 0;
    int ioDemand = 0;
    double utilization = 0.0;
    bool realTime = false;
    bool periodic = false;
};

class WorkloadGenerator {
public:
    static std::vector<GeneratedTask> generate(const GenConfig& cfg);
    static WorkloadMetadata workloadMetadata(const std::vector<GeneratedTask>& tasks);
    static std::string toFileText(const std::vector<GeneratedTask>& tasks);
    static std::string fileHash(const std::string& text);
    static std::string workloadId(const std::vector<GeneratedTask>& tasks, int seed);
    static GenConfig configForProfile(const std::string& profileId, int taskCount, int seed, double utilizationOverride = -1.0);
    static bool isValidProfile(const std::string& profileId);
    static std::vector<GeneratedTask> generateForProfile(const std::string& profileId, int taskCount, int seed, double utilizationOverride = -1.0);
    // Convert to application TaskSpec / Workload for engine execution
    static std::vector<GeneratedTask> validateOrThrow(const std::vector<GeneratedTask>& tasks);
};

} // namespace benchmark
} // namespace ahs
