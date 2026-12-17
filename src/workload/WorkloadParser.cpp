#include "WorkloadParser.h"

#include <cctype>
#include <fstream>
#include <optional>
#include <unordered_set>

namespace ahs {

namespace {
int parseInteger(std::string_view text) {
    std::size_t consumed = 0;
    const int value = std::stoi(std::string(text), &consumed);
    if (consumed != text.size()) throw std::invalid_argument("trailing characters in integer");
    return value;
}
} // namespace

WorkloadParser::WorkloadParser(std::string_view filename)
    : filename_(filename), error_{} {}

Workload WorkloadParser::parse() {
    std::ifstream input(filename_);

    if (!input.is_open()) {
        fail("Unable to open workload file.", 0);
        return Workload();
    }

    return parse(input);
}

Workload WorkloadParser::parse(std::istream& input) {
    error_ = {};
    Workload workload;
    std::vector<Task> pendingTasks;

    std::string line;
    std::size_t lineNumber = 0;

    std::unordered_set<int> ids;
    std::optional<int> currentTaskId;
    std::size_t currentTaskLine = 0;

    std::vector<std::pair<PhaseType, int>> phaseBuffer;

    int arrivalTime = 0;
    int priority = 0;
    int deadline = 0;
    int period = 0;
    int wcet = 0;

    bool hasArrival = false;
    bool hasPriority = false;
    bool hasDeadline = false;
    bool hasPeriod = false;
    bool hasWcet = false;
    std::optional<TaskCriticality> criticality;
    bool hasPhases = false;

    auto flushTask = [&] {
        if (!currentTaskId.has_value()) {
            return;
        }

        if (!hasArrival) {
            fail(
                "Missing required field arrival.",
                currentTaskLine,
                *currentTaskId
            );
            return;
        }

        if (!hasPriority) {
            fail(
                "Missing required field priority.",
                currentTaskLine,
                *currentTaskId
            );
            return;
        }

        if (!hasDeadline) {
            fail(
                "Missing required field deadline.",
                currentTaskLine,
                *currentTaskId
            );
            return;
        }

        if (!hasPeriod) {
            fail(
                "Missing required field period.",
                currentTaskLine,
                *currentTaskId
            );
            return;
        }

        if (!hasWcet) {
            fail(
                "Missing required field wcet.",
                currentTaskLine,
                *currentTaskId
            );
            return;
        }

        if (!hasPhases) {
            fail(
                "Missing phases for task.",
                currentTaskLine,
                *currentTaskId
            );
            return;
        }

        if (criticality && *criticality != TaskCriticality::UNSPECIFIED && deadline <= 0) {
            fail("Criticality requires a positive deadline.", currentTaskLine, *currentTaskId);
            return;
        }

        Task task(
            *currentTaskId,
            arrivalTime,
            priority,
            deadline,
            period,
            wcet,
            criticality.value_or(TaskCriticality::UNSPECIFIED)
        );

        for (const auto& phase : phaseBuffer) {
            task.addPhase(phase.first, phase.second);
        }

        pendingTasks.push_back(std::move(task));

        currentTaskId.reset();
        phaseBuffer.clear();

        arrivalTime = 0;
        priority = 0;
        deadline = 0;
        period = 0;
        wcet = 0;

        hasArrival = false;
        hasPriority = false;
        hasDeadline = false;
        hasPeriod = false;
        hasWcet = false;
        criticality.reset();
        hasPhases = false;
    };

    while (std::getline(input, line)) {
        ++lineNumber;

        const auto raw = trim(line);

        /*
         * Blank lines are valid and ignored.
         */
        if (raw.empty()) {
            continue;
        }

        /*
         * Comment-only lines are valid and ignored.
         *
         * Existing workload files use '#' for comments.
         * This also allows comment-only workload files such as
         * empty_workload.txt to represent an empty workload.
         */
        if (raw.front() == '#') {
            continue;
        }

        /*
         * Start of a new task.
         */
        if (startsWith(raw, "TASK ")) {
            flushTask();

            if (!error_.message.empty()) {
                return Workload();
            }

            currentTaskLine = lineNumber;

            const auto idText = trim(raw.substr(5));

            if (idText.empty()) {
                fail(
                    "TASK header missing ID.",
                    lineNumber
                );
                return workload;
            }

            int id = 0;

            try {
                id = parseInteger(idText);
            } catch (...) {
                fail(
                    "Invalid task ID.",
                    lineNumber
                );
                return workload;
            }

            if (id < 0) {
                fail(
                    "Task ID must be non-negative.",
                    lineNumber
                );
                return workload;
            }

            if (!ids.insert(id).second) {
                fail(
                    "Duplicate task ID.",
                    lineNumber,
                    id
                );
                return workload;
            }

            currentTaskId = id;
            continue;
        }

        /*
         * Any non-comment/non-empty line outside a TASK block
         * is invalid.
         */
        if (!currentTaskId.has_value()) {
            fail(
                "Task definition must start with TASK header.",
                lineNumber
            );
            return workload;
        }

        const auto delimiterPos = raw.find('=');

        if (delimiterPos == std::string::npos) {
            fail(
                "Malformed field; expected key=value.",
                lineNumber,
                *currentTaskId
            );
            return workload;
        }

        const auto key = trim(
            raw.substr(0, delimiterPos)
        );

        const auto value = trim(
            raw.substr(delimiterPos + 1)
        );

        if (value.empty()) {
            fail(
                "Field value is missing.",
                lineNumber,
                *currentTaskId
            );
            return workload;
        }

        /*
         * ARRIVAL
         */
        if (key == "arrival") {
            int parsedArrival = 0;

            try {
                parsedArrival = parseInteger(value);
            } catch (...) {
                fail(
                    "Invalid arrival time.",
                    lineNumber,
                    *currentTaskId
                );
                return workload;
            }

            if (parsedArrival < 0) {
                fail(
                    "Arrival must be non-negative.",
                    lineNumber,
                    *currentTaskId
                );
                return workload;
            }

            arrivalTime = parsedArrival;
            hasArrival = true;
        }

        /*
         * PRIORITY
         */
        else if (key == "priority") {
            int parsedPriority = 0;

            try {
                parsedPriority = parseInteger(value);
            } catch (...) {
                fail(
                    "Invalid priority.",
                    lineNumber,
                    *currentTaskId
                );
                return workload;
            }

            if (parsedPriority < 0) {
                fail(
                    "Priority must be non-negative.",
                    lineNumber,
                    *currentTaskId
                );
                return workload;
            }

            priority = parsedPriority;
            hasPriority = true;
        }

        /*
         * DEADLINE
         */
        else if (key == "deadline") {
            int parsedDeadline = 0;

            try {
                parsedDeadline = parseInteger(value);
            } catch (...) {
                fail(
                    "Invalid deadline.",
                    lineNumber,
                    *currentTaskId
                );
                return workload;
            }

            if (parsedDeadline < 0) {
                fail(
                    "Deadline must be non-negative.",
                    lineNumber,
                    *currentTaskId
                );
                return workload;
            }

            deadline = parsedDeadline;
            hasDeadline = true;
        }

        /*
         * PERIOD
         */
        else if (key == "period") {
            int parsedPeriod = 0;

            try {
                parsedPeriod = parseInteger(value);
            } catch (...) {
                fail(
                    "Invalid period.",
                    lineNumber,
                    *currentTaskId
                );
                return workload;
            }

            if (parsedPeriod < 0) {
                fail(
                    "Period must be non-negative.",
                    lineNumber,
                    *currentTaskId
                );
                return workload;
            }

            period = parsedPeriod;
            hasPeriod = true;
        }

        /*
         * WCET
         */
        else if (key == "wcet") {
            int parsedWcet = 0;

            try {
                parsedWcet = parseInteger(value);
            } catch (...) {
                fail(
                    "Invalid WCET.",
                    lineNumber,
                    *currentTaskId
                );
                return workload;
            }

            if (parsedWcet < 0) {
                fail(
                    "WCET must be non-negative.",
                    lineNumber,
                    *currentTaskId
                );
                return workload;
            }

            wcet = parsedWcet;
            hasWcet = true;
        }

        /*
         * PHASES
         */
        else if (key == "criticality") {
            if (criticality || !(criticality = parseTaskCriticality(value))) {
                fail("Invalid or duplicate criticality.", lineNumber, *currentTaskId);
                return workload;
            }
        }
        else if (key == "phases") {
            if (hasPhases) {
                fail(
                    "Duplicate phases field.",
                    lineNumber,
                    *currentTaskId
                );
                return workload;
            }

            std::string phaseText(value);
            std::size_t start = 0;

            while (start < phaseText.size()) {
                const auto comma = phaseText.find(
                    ',',
                    start
                );

                const auto token = trim(
                    phaseText.substr(
                        start,
                        comma - start
                    )
                );

                const auto colon = token.find(':');

                if (colon == std::string::npos) {
                    fail(
                        "Invalid phase format.",
                        lineNumber,
                        *currentTaskId
                    );
                    return workload;
                }

                const auto typeText = trim(
                    token.substr(0, colon)
                );

                const auto durationText = trim(
                    token.substr(colon + 1)
                );

                if (
                    typeText.empty() ||
                    durationText.empty()
                ) {
                    fail(
                        "Invalid phase format.",
                        lineNumber,
                        *currentTaskId
                    );
                    return workload;
                }

                PhaseType phaseType;

                try {
                    phaseType = parsePhaseType(
                        typeText
                    );
                } catch (const std::invalid_argument&) {
                    fail(
                        "Invalid phase type.",
                        lineNumber,
                        *currentTaskId
                    );
                    return workload;
                }

                int duration = 0;

                try {
                    duration = parseInteger(durationText);
                } catch (...) {
                    fail(
                        "Invalid phase duration.",
                        lineNumber,
                        *currentTaskId
                    );
                    return workload;
                }

                if (duration <= 0) {
                    fail(
                        "Phase duration must be positive.",
                        lineNumber,
                        *currentTaskId
                    );
                    return workload;
                }

                phaseBuffer.emplace_back(
                    phaseType,
                    duration
                );

                hasPhases = true;

                if (comma == std::string::npos) {
                    break;
                }

                start = comma + 1;
            }
        }

        /*
         * Unknown field.
         */
        else {
            fail(
                "Unknown field.",
                lineNumber,
                *currentTaskId
            );
            return workload;
        }
    }

    /*
     * Flush the final task.
     */
    if (currentTaskId.has_value()) {
        flushTask();

        if (!error_.message.empty()) {
            return Workload();
        }
    }

    /*
     * If parsing failed, return an invalid/empty workload.
     */
    if (!error_.message.empty()) {
        return Workload();
    }

    /*
     * Move successfully parsed tasks into the workload.
     */
    for (auto& task : pendingTasks) {
        workload.addTask(std::move(task));
    }

    /*
     * IMPORTANT:
     *
     * An empty workload is valid.
     *
     * The existing project contains empty_workload.txt, whose
     * purpose is to exercise CPU-idle behavior. Therefore an
     * empty workload must not itself be treated as a parser error.
     *
     * Do NOT call fail("Workload is empty.", 0) here.
     */

    return workload;
}

const WorkloadParser::ParseError&
WorkloadParser::error() const noexcept {
    return error_;
}

bool WorkloadParser::succeeded() const noexcept {
    return error_.message.empty();
}

void WorkloadParser::fail(
    std::string message,
    std::size_t line,
    std::size_t taskId
) {
    if (error_.message.empty()) {
        error_.message = std::move(message);
        error_.line = line;
        error_.taskId = taskId;
    }
}

std::string WorkloadParser::trim(
    std::string_view input
) {
    std::size_t begin = 0;
    std::size_t end = input.size();

    while (
        begin < end &&
        std::isspace(
            static_cast<unsigned char>(
                input[begin]
            )
        )
    ) {
        ++begin;
    }

    while (
        end > begin &&
        std::isspace(
            static_cast<unsigned char>(
                input[end - 1]
            )
        )
    ) {
        --end;
    }

    return std::string(
        input.substr(
            begin,
            end - begin
        )
    );
}

bool WorkloadParser::startsWith(
    std::string_view input,
    std::string_view prefix
) {
    return input.size() >= prefix.size() &&
           input.substr(
               0,
               prefix.size()
           ) == prefix;
}

PhaseType WorkloadParser::parsePhaseType(
    std::string_view text
) {
    const auto upper = trim(text);

    if (upper == "CPU") {
        return PhaseType::CPU;
    }

    if (upper == "IO") {
        return PhaseType::IO;
    }

    throw std::invalid_argument(
        "Unknown phase type."
    );
}

} // namespace ahs
