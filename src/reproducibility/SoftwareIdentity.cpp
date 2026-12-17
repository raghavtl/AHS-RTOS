#include "SoftwareIdentity.h"
#include <sstream>

#ifndef AHS_GIT_COMMIT
#define AHS_GIT_COMMIT "unknown"
#endif
#ifndef AHS_BUILD_TYPE
#define AHS_BUILD_TYPE "unknown"
#endif
#ifndef AHS_BUILD_TIMESTAMP
#define AHS_BUILD_TIMESTAMP "unknown"
#endif
#ifndef AHS_SOURCE_FINGERPRINT
#define AHS_SOURCE_FINGERPRINT "unknown"
#endif

namespace ahs {
namespace reproducibility {

static std::string compilerString() {
#if defined(__clang__)
    return std::string("clang ") + __clang_version__;
#elif defined(__GNUC__)
    return std::string("gcc ") + __VERSION__;
#elif defined(_MSC_VER)
    return std::string("msvc ") + std::to_string(_MSC_VER);
#else
    return std::string(__VERSION__);
#endif
}

static std::string cppStandardString() {
#if __cplusplus == 202002L
    return "C++20";
#elif __cplusplus == 201703L
    return "C++17";
#elif __cplusplus == 201402L
    return "C++14";
#else
    return std::to_string(__cplusplus);
#endif
}

static std::string osString() {
#if defined(_WIN32)
    return "Windows";
#elif defined(__linux__)
    return "Linux";
#elif defined(__APPLE__)
    return "macOS";
#else
    return "unknown";
#endif
}

SoftwareIdentity SoftwareIdentity::current() {
    SoftwareIdentity id;
    id.projectVersion = "1.0.0";
    id.gitCommit = AHS_GIT_COMMIT;
    id.buildType = AHS_BUILD_TYPE;
    id.compiler = compilerString();
    id.cppStandard = cppStandardString();
    id.os = osString();
    id.buildTimestamp = AHS_BUILD_TIMESTAMP;
    id.sourceFingerprint = AHS_SOURCE_FINGERPRINT;
    // Honest fallback: if git commit is empty, keep unknown
    if (id.gitCommit.empty()) id.gitCommit = "unknown";
    if (id.buildType.empty()) id.buildType = "unknown";
    return id;
}

std::string SoftwareIdentity::toString() const {
    std::ostringstream oss;
    oss << "projectVersion=" << projectVersion << ";"
        << "gitCommit=" << gitCommit << ";"
        << "buildType=" << buildType << ";"
        << "compiler=" << compiler << ";"
        << "cppStandard=" << cppStandard << ";"
        << "os=" << os << ";"
        << "buildTimestamp=" << buildTimestamp << ";"
        << "sourceFingerprint=" << sourceFingerprint;
    return oss.str();
}

std::string SoftwareIdentity::canonicalString() const {
    // Deterministic part only, excludes timestamp
    std::ostringstream oss;
    oss << "projectVersion=" << projectVersion << ";"
        << "gitCommit=" << gitCommit << ";"
        << "buildType=" << buildType << ";"
        << "compiler=" << compiler << ";"
        << "cppStandard=" << cppStandard << ";"
        << "os=" << os;
    return oss.str();
}

} // namespace reproducibility
} // namespace ahs
