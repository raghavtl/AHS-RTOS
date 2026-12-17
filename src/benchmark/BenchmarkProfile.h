#pragma once
#include <string>
#include <vector>

namespace ahs {
namespace benchmark {

enum class ProfileKind {
    CPU_BOUND,
    IO_BOUND,
    BALANCED,
    DEADLINE_SENSITIVE,
    LOW_UTILIZATION,
    MEDIUM_UTILIZATION,
    HIGH_UTILIZATION,
    OVERLOADED,
    STAGGERED_ARRIVAL,
    BURSTY,
    MULTICORE_BALANCED,
    MULTICORE_IMBALANCED,
    MIXED
};

struct ProfileDescriptor {
    std::string id;          // machine id e.g., "cpu-bound"
    std::string displayName; // e.g., "CPU-bound"
    std::string description;
    ProfileKind kind;
};

const std::vector<ProfileDescriptor>& allProfiles();
const ProfileDescriptor* findProfile(const std::string& id);
std::vector<std::string> profileIds();
std::string profileDisplayName(const std::string& id);

} // namespace benchmark
} // namespace ahs
