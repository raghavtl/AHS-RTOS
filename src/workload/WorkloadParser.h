#pragma once

#include <string>
#include <string_view>
#include <iosfwd>
#include "Workload.h"

namespace ahs {

class WorkloadParser {
public:
    struct ParseError {
        std::string message;
        std::size_t line = 0;
        std::size_t taskId = 0;
    };

    explicit WorkloadParser(std::string_view filename);

    [[nodiscard]] Workload parse();
    [[nodiscard]] Workload parse(std::istream& input);
    [[nodiscard]] const ParseError& error() const noexcept;
    [[nodiscard]] bool succeeded() const noexcept;

private:
    std::string filename_;
    ParseError error_;

    void fail(std::string message, std::size_t line, std::size_t taskId = 0);
    static std::string trim(std::string_view input);
    static bool startsWith(std::string_view input, std::string_view prefix);
    static PhaseType parsePhaseType(std::string_view text);
};

} // namespace ahs
