#pragma once

#include <cstddef>
#include <memory>
#include <string>

#include "../../execution/ExecutionEngine.h"
#include "../../execution/ExecutionResult.h"
#include "../../scheduler/Scheduler.h"
#include "../../workload/Workload.h"

namespace ahs {
namespace app {

/*
 * Phase 19 execution boundary.
 *
 * Invokes the existing verified ExecutionEngine with the configuration the
 * scheduler adapter resolved. The engine is never modified; this adapter
 * only forwards the plan.
 */
class ExecutionAdapter {
public:
    // True when execution actually ran (scheduler was non-null).
    [[nodiscard]] bool run(const Workload& workload,
                           std::unique_ptr<Scheduler> scheduler,
                           std::size_t coreCount,
                           bool adaptiveBalancing,
                           bool globalScheduling,
                           ExecutionResult& outResult) const {
        if (!scheduler) {
            return false;
        }
        ExecutionEngine engine(workload, std::move(scheduler), coreCount,
                               adaptiveBalancing,
                               /* imbalanceThreshold = */ 0.25,
                               globalScheduling);
        outResult = engine.run();
        return true;
    }
};

} // namespace app
} // namespace ahs