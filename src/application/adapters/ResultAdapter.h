#pragma once

#include <iosfwd>

#include "../../experiment/JsonResultWriter.h"
#include "../ExperimentResult.h"

namespace ahs {
namespace app {

/*
 * Phase 19 -> Phase 18 result adapter.
 *
 * Serializes an ExperimentResult through the EXISTING Phase 18 writer
 * (writeExperimentJson) with the exact same JsonExperimentData the CLI
 * builds for the corresponding mode, so an experiment requested through
 * Phase 19 and the same experiment requested through the CLI produce
 * byte-identical Phase 18 JSON documents.
 */
class ResultAdapter {
public:
    // Writes one Phase 18 JSON document for a serializable result.
    // `experimentId` is an API-session correlation label (EXP-###) embedded
    // in the document; an empty value keeps the bytes identical to the
    // standalone CLI output.
    [[nodiscard]] bool writePhase18Json(const ExperimentResult& result,
                                        std::ostream& out,
                                        const std::string& experimentId =
                                            std::string()) const;

private:
    [[nodiscard]] ahs::experiment::JsonExperimentData toJsonExperimentData(
        const ExperimentResult& result) const;
};

} // namespace app
} // namespace ahs