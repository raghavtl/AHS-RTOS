#include "ExperimentCanonical.h"
#include "../application/SchedulerNames.h"
#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <sstream>

namespace ahs {
namespace reproducibility {

static std::string phaseTypeCanonical(PhaseType t) {
    return t == PhaseType::CPU ? "cpu" : "io";
}

std::string ExperimentCanonical::canonicalizeTask(const ahs::app::TaskSpec& task) {
    std::ostringstream oss;
    oss << "id=" << task.id << ";"
        << "arrival=" << task.arrival << ";"
        << "priority=" << task.priority << ";"
        << "deadline=" << task.deadline << ";"
        << "period=" << task.period << ";"
        << "wcet=" << task.wcet << ";";
    if (task.criticality != TaskCriticality::UNSPECIFIED) {
        oss << "criticality=" << taskCriticalityName(task.criticality) << ";";
    }
    oss << "phases=[";
    for (size_t i = 0; i < task.phases.size(); ++i) {
        if (i) oss << ",";
        oss << phaseTypeCanonical(task.phases[i].type) << ":" << task.phases[i].duration;
    }
    oss << "]";
    return oss.str();
}

std::string ExperimentCanonical::canonicalize(const Workload& workload) {
    // Collect tasks, sort by id for deterministic order
    std::vector<const Task*> tasks;
    for (const auto& t : workload.tasks()) tasks.push_back(&t);
    std::sort(tasks.begin(), tasks.end(), [](const Task* a, const Task* b){ return a->getId() < b->getId(); });
    std::ostringstream oss;
    oss << "workload{taskCount=" << workload.taskCount() << ";tasks=[";
    for (size_t i = 0; i < tasks.size(); ++i) {
        if (i) oss << ",";
        const Task& task = *tasks[i];
        oss << "id=" << task.getId() << ";arrival=" << task.getArrivalTime()
            << ";priority=" << task.getPriority() << ";deadline=" << task.getDeadline()
            << ";period=" << task.getPeriod() << ";wcet=" << task.getWcet() << ";";
        if (task.getCriticality() != TaskCriticality::UNSPECIFIED) {
            oss << "criticality=" << taskCriticalityName(task.getCriticality()) << ";";
        }
        oss << "phases=[";
        const auto& phases = task.getPhases();
        for (size_t p = 0; p < phases.size(); ++p) {
            if (p) oss << ",";
            oss << phaseTypeCanonical(phases[p].type) << ":" << phases[p].duration;
        }
        oss << "]";
    }
    oss << "]}";
    return oss.str();
}

std::string ExperimentCanonical::canonicalize(const ahs::app::ExperimentRequest& request,
                                               bool legacy) {
    std::ostringstream oss;
    const auto text = [legacy](const std::string& value) {
        return legacy ? value : std::to_string(value.size()) + ":" + value;
    };
    if (!legacy) oss << "request-v2;";
    // Scheduler normalized to engine id (gedf -> phase17 etc.) for canonical identity
    std::string sched = ahs::app::apiSchedulerId(request.scheduler);
    oss << "scheduler=" << sched << ";";
    oss << "coreCount=" << request.coreCount << ";";
    if (request.roundRobinQuantum.has_value()) oss << "quantum=" << *request.roundRobinQuantum << ";";
    else oss << "quantum=null;";
    // Workload: file xor tasks. For canonical, we inline tasks sorted by id, file path as-is (sorted not needed)
    if (request.workload.file.has_value()) {
        oss << "workloadFile=" << text(*request.workload.file) << ";";
        oss << "workloadTasks=[];";
    } else {
        oss << "workloadFile=null;";
        // Sort tasks by id for determinism
        auto tasks = request.workload.tasks;
        std::sort(tasks.begin(), tasks.end(), [](const auto& a, const auto& b){ return a.id < b.id; });
        oss << "workloadTasks=[";
        for (size_t i = 0; i < tasks.size(); ++i) {
            if (i) oss << ",";
            oss << canonicalizeTask(tasks[i]);
        }
        oss << "];";
    }
    // Metadata sorted by key (already sorted in std::map)
    oss << "experimentName=" << text(request.experimentName) << ";";
    oss << "description=" << text(request.description) << ";";
    oss << "metadata={";
    bool first = true;
    for (auto& kv : request.metadata) {
        if (!first) oss << ",";
        first = false;
        oss << text(kv.first) << "=" << text(kv.second);
    }
    oss << "};";
    // Phase 24 seed/repetition (explicit, deterministic)
    if (request.seed.has_value()) oss << "seed=" << *request.seed << ";";
    else oss << "seed=null;";
    if (request.repetition.has_value()) oss << "repetition=" << *request.repetition << ";";
    else oss << "repetition=null;";
    return oss.str();
}

std::string ExperimentCanonical::hash(const std::string& canonical) {
    // FNV-1a 64-bit
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : canonical) { h ^= c; h *= 1099511628211ULL; }
    std::ostringstream oss;
    oss << std::hex << std::setw(16) << std::setfill('0') << h;
    return oss.str();
}

std::string ExperimentCanonical::workloadHash(const ahs::app::ExperimentRequest& request) {
    if (request.workload.file.has_value()) {
        // File path is not the hash; we need to hash the file content if exists, otherwise path.
        // For canonical, we hash the request's workloadTasks canonical if file not inline.
        // To keep deterministic without filesystem, hash the canonical workloadTasks part.
        // We'll just hash the file string as fallback.
        return hash("file:" + *request.workload.file);
    }
    auto tasks = request.workload.tasks;
    std::sort(tasks.begin(), tasks.end(), [](const auto& a, const auto& b){ return a.id < b.id; });
    std::ostringstream oss;
    for (auto& t : tasks) oss << canonicalizeTask(t) << ";";
    return hash(oss.str());
}

std::string ExperimentCanonical::workloadHash(const Workload& workload) {
    return hash(canonicalize(workload));
}

} // namespace reproducibility
} // namespace ahs
