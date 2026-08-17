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
    [[nodiscard]] bool writePhase18Json(const ExperimentResult& result,
                                        std::ostream& out) const;

private:
    [[nodiscard]] ahs::experiment::JsonExperimentData toJsonExperimentData(
        const ExperimentResult& result) const;
};

} // namespace app
} // namespace ahs