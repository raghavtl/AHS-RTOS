#include "BenchmarkProfile.h"

namespace ahs {
namespace benchmark {

const std::vector<ProfileDescriptor>& allProfiles() {
    static const std::vector<ProfileDescriptor> kProfiles = {
        {"cpu-bound", "CPU-bound", "CPU-heavy tasks, no I/O, moderate utilization", ProfileKind::CPU_BOUND},
        {"io-bound", "I/O-bound", "I/O-heavy tasks (~60% I/O share)", ProfileKind::IO_BOUND},
        {"balanced", "Balanced", "Balanced CPU/I/O mix (~30% I/O)", ProfileKind::BALANCED},
        {"deadline-sensitive", "Deadline-sensitive", "Tight deadlines, high utilization, short periods", ProfileKind::DEADLINE_SENSITIVE},
        {"low-utilization", "Low utilization", "Real-time tasks U~0.25", ProfileKind::LOW_UTILIZATION},
        {"medium-utilization", "Medium utilization", "Real-time tasks U~0.60", ProfileKind::MEDIUM_UTILIZATION},
        {"high-utilization", "High utilization", "Real-time tasks U~0.85", ProfileKind::HIGH_UTILIZATION},
        {"overloaded", "Overloaded", "Over-utilized U~1.40 (unschedulable)", ProfileKind::OVERLOADED},
        {"staggered-arrival", "Staggered-arrival", "Non-zero arrival offsets", ProfileKind::STAGGERED_ARRIVAL},
        {"bursty", "Bursty", "Clustered arrivals in bursts", ProfileKind::BURSTY},
        {"multicore-balanced", "Multicore-balanced", "Balanced load across cores", ProfileKind::MULTICORE_BALANCED},
        {"multicore-imbalanced", "Multicore-imbalanced", "One heavy task, rest light", ProfileKind::MULTICORE_IMBALANCED},
        {"mixed", "Mixed", "Mix of real-time and best-effort tasks", ProfileKind::MIXED},
    };
    return kProfiles;
}

const ProfileDescriptor* findProfile(const std::string& id) {
    for (const auto& p : allProfiles()) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

std::vector<std::string> profileIds() {
    std::vector<std::string> ids;
    for (const auto& p : allProfiles()) ids.push_back(p.id);
    return ids;
}

std::string profileDisplayName(const std::string& id) {
    const auto* p = findProfile(id);
    return p ? p->displayName : id;
}

} // namespace benchmark
} // namespace ahs
