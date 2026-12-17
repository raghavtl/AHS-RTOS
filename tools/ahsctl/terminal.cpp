#include "terminal.h"
#include <algorithm>
#include <cmath>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace ctl {
namespace term {

namespace {

constexpr const char* kBlock = "\xE2\x96\x88";

void enableUtf8Console() {
#ifdef _WIN32
    static bool initialized = false;

    if (!initialized) {
        SetConsoleOutputCP(CP_UTF8);
        SetConsoleCP(CP_UTF8);
        initialized = true;
    }
#endif
}

double clampFraction(double value) {
    if (!std::isfinite(value)) {
        return 0.0;
    }

    return std::max(0.0, std::min(1.0, value));
}

}  // namespace

std::string rule(char fill, int width) {
    if (width <= 0) {
        return {};
    }

    return std::string(static_cast<std::size_t>(width), fill);
}

std::string section(int number, const std::string& title) {
    enableUtf8Console();

    std::string result;

    result += rule();
    result += "\n";

    if (number >= 0 && number < 10) {
        result += " 0";
        result += std::to_string(number);
    } else {
        result += " ";
        result += std::to_string(number);
    }

    result += ". ";
    result += title;
    result += "\n";
    result += rule();

    return result;
}

std::string banner(const std::string& title) {
    enableUtf8Console();

    std::string result;

    result += rule('=');
    result += "\n";
    result += title;
    result += "\n";
    result += rule('=');

    return result;
}

std::string bar16(double fraction) {
    enableUtf8Console();

    constexpr int kCells = 16;

    fraction = clampFraction(fraction);

    int filledCells =
        static_cast<int>(std::floor(
            fraction * static_cast<double>(kCells) + 0.5));

    filledCells = std::max(0, std::min(kCells, filledCells));

    std::string result;
    result.reserve(static_cast<std::size_t>(2 + kCells * 3));

    result += "|";

    for (int i = 0; i < filledCells; ++i) {
        result += kBlock;
    }

    /*
     * Use spaces for the unfilled part.
     *
     * This gives the requested visual:
     *
     * |████████████----|
     *
     * conceptually, but without introducing a second Unicode glyph
     * that can create another Windows-console encoding problem.
     */
    for (int i = filledCells; i < kCells; ++i) {
        result += ' ';
    }

    result += "|";

    return result;
}

}  // namespace term
}  // namespace ctl