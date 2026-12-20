/*
 * AHS-RTOS control terminal - shared primitives.
 *
 * These helpers are shared by the command layer (main.cpp) and the report
 * module (report.cpp). They are pure presentation/transport primitives:
 * JSON field access, operator session state paths, deterministic number
 * formatting and the engine trace-type vocabulary. No scheduling or engine
 * logic lives here.
 */

#ifndef AHS_CTL_UTIL_H_
#define AHS_CTL_UTIL_H_

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "src/api/ApiJson.h"
#include "src/application/SchedulerNames.h"

namespace ctl {

using JsonValue = ahs::api::JsonValue;

constexpr const char* kStateEnv = "AHS_CTL_STATE_DIR";

struct Config {
    std::string host = "127.0.0.1";
    std::uint16_t port = 8080;
    std::string stateDir;
};

inline std::string homeDir() {
    const char* userProfile = std::getenv("USERPROFILE");
    if (userProfile != nullptr && *userProfile != '\0') {
        return userProfile;
    }
    return ".";
}

inline std::string defaultStateDir() {
    const char* env = std::getenv(kStateEnv);
    if (env != nullptr && *env != '\0') {
        return env;
    }
    std::string dir = homeDir();
    if (!dir.empty() && dir.back() != '\\' && dir.back() != '/') {
        dir += "\\";
    }
    return dir + ".ahsrtos";
}

inline std::string pathOf(const Config& config, const std::string& name) {
    std::string dir = config.stateDir;
    if (dir.empty()) {
        dir = defaultStateDir();
    }
    if (dir.back() != '\\' && dir.back() != '/') {
        dir += "\\";
    }
    return dir + name;
}

inline std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return "";
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

inline bool writeFile(const std::string& path, const std::string& content) {
    const std::size_t slash = path.find_last_of("\\/");
    if (slash != std::string::npos) {
        const std::string dir = path.substr(0, slash);
        if (CreateDirectoryA(dir.c_str(), nullptr) == 0 &&
            GetLastError() != ERROR_ALREADY_EXISTS) {
            return false;
        }
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << content;
    out.flush();
    return static_cast<bool>(out);
}

inline std::string taskLabel(long long id) {
    return "T" + std::to_string(id);
}

inline std::string pct(double value, int decimals = 0) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(decimals) << (value * 100.0) << "%";
    return out.str();
}

inline std::string joined(const std::vector<std::string>& parts,
                          const std::string& separator) {
    std::string result;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            result += separator;
        }
        result += parts[i];
    }
    return result;
}

// Engine trace names (see JsonResultWriter eventCountName).
inline std::string eventTypeName(const std::string& type) {
    static const std::map<std::string, std::string> names = {
        {"ARRIVED", "ARRIVED"},
        {"CPU", "CPU_STARTED"},
        {"CPU_COMPLETED", "CPU_COMPLETED"},
        {"IO", "IO_STARTED"},
        {"IO_COMPLETED", "IO_COMPLETED"},
        {"COMPLETED", "COMPLETED"},
        {"CPU_IDLE", "CPU_IDLE"},
        {"PREEMPTED", "PREEMPTED"},
        {"MIGRATED", "MIGRATED"},
        {"STOLEN", "STOLEN"},
    };
    const auto found = names.find(type);
    return found == names.end() ? type : found->second;
}

// Centralized scheduler display name mapping - delegates to the single
// authoritative naming source shared with the engine and the dashboard
// (src/application/SchedulerNames.h). No separate id->name table lives in
// the terminal.
inline std::string schedulerDisplayName(const std::string& identifier) {
    return ahs::app::schedulerDisplayName(identifier);
}

// Maps any operator-facing scheduler spelling onto the identifier the
// engine accepts for POST /experiments (public "gedf" -> engine "phase17").
inline std::string apiSchedulerId(const std::string& identifier) {
    return ahs::app::apiSchedulerId(identifier);
}

// Returns the node at `path` under `root`, or nullptr when absent.
inline const JsonValue* at(const JsonValue& root,
                           const std::vector<std::string>& path) {
    const JsonValue* current = &root;
    for (const std::string& key : path) {
        current = current->find(key);
        if (current == nullptr) {
            return nullptr;
        }
    }
    return current;
}

inline long long intOf(const JsonValue* value, long long fallback = 0) {
    if (value == nullptr) {
        return fallback;
    }
    const auto integer = value->asInteger();
    if (integer.has_value()) {
        return *integer;
    }
    const auto number = value->asNumber();
    return number.has_value() ? static_cast<long long>(*number) : fallback;
}

// Double access including integer values (utilization fractions etc.).
inline double doubleOf(const JsonValue* value, double fallback = 0.0) {
    if (value == nullptr) {
        return fallback;
    }
    const auto number = value->asNumber();
    return number.has_value() ? *number : fallback;
}

inline bool boolOf(const JsonValue* value) {
    if (value == nullptr) {
        return false;
    }
    const auto boolean = value->asBoolean();
    return boolean.has_value() && *boolean;
}

inline std::string stringOf(const JsonValue* value,
                            const std::string& fallback = "") {
    if (value == nullptr) {
        return fallback;
    }
    const std::string* text = value->asString();
    return text != nullptr ? *text : fallback;
}

}  // namespace ctl

#endif  // AHS_CTL_UTIL_H_