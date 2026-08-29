#pragma once
#include "../benchmark/BenchmarkConfig.h"
#include "ApiErrors.h"
#include "ApiJson.h"
#include <optional>

namespace ahs {
namespace api {

class BenchmarkRequestMapper {
public:
    // Maps JSON document to BenchmarkConfig; on failure returns nullopt with error.
    [[nodiscard]] std::optional<ahs::benchmark::BenchmarkConfig> map(
        const JsonValue& document, ApiError& error) const;
};

} // namespace api
} // namespace ahs
