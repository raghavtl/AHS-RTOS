#pragma once
#include <string>

namespace ahs {
namespace reproducibility {

// Research-grade software/build identity. Never fabricated: if a value cannot be
// reliably obtained, it is set to "unknown" or "not_available" and reported honestly.
struct SoftwareIdentity {
    std::string projectVersion = "1.0.0";
    std::string gitCommit = "unknown";
    std::string buildType = "unknown";
    std::string compiler = "unknown";
    std::string cppStandard = "unknown";
    std::string os = "unknown";
    std::string buildTimestamp = "unknown"; // ISO8601, not used for deterministic identity

    std::string sourceFingerprint = "unknown";

    static SoftwareIdentity current();
    std::string toString() const;
    // Deterministic part (excludes timestamp)
    std::string canonicalString() const;
};

} // namespace reproducibility
} // namespace ahs
