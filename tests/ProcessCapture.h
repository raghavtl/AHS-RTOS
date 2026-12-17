#pragma once

#include <cstdio>
#include <string>
#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace ahs::test {

inline std::string executableCommand(const std::string& filename) {
#ifdef _WIN32
    return "call \"" + filename + "\"";
#else
    std::string quoted = "'";
    for (const char c : filename) quoted += c == '\'' ? "'\\''" : std::string(1, c);
    return quoted + "'";
#endif
}

inline FILE* openCommand(const std::string& command) {
#ifdef _WIN32
    return _popen(command.c_str(), "r");
#else
    return popen(command.c_str(), "r");
#endif
}

inline int closeCommand(FILE* pipe) {
#ifdef _WIN32
    return _pclose(pipe);
#else
    const int status = pclose(pipe);
    return status >= 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

} // namespace ahs::test
