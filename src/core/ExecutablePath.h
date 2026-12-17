#pragma once

#include <filesystem>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace ahs {

inline std::filesystem::path executableDirectory() {
#ifdef _WIN32
    wchar_t path[32768];
    const auto length = GetModuleFileNameW(nullptr, path, sizeof(path) / sizeof(*path));
    if (!length || length >= sizeof(path) / sizeof(*path)) return {};
    return std::filesystem::path(path).parent_path();
#else
    std::error_code error;
    const auto path = std::filesystem::read_symlink("/proc/self/exe", error);
    return error ? std::filesystem::path{} : path.parent_path();
#endif
}

} // namespace ahs
