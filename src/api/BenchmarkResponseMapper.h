#pragma once
#include "../benchmark/BenchmarkResult.h"
#include "../benchmark/BenchmarkConfig.h"
#include "ApiJson.h"
#include "HttpServer.h"

namespace ahs {
namespace api {

class BenchmarkResponseMapper {
public:
    // Build success JSON for a completed benchmark dataset
    JsonValue mapDataset(const ahs::benchmark::BenchmarkDataset& dataset) const;
    // Build profiles catalog JSON
    JsonValue mapProfiles() const;
    // Build list JSON for stored benchmark ids
    JsonValue mapList(const std::vector<std::string>& ids) const;
    // Build error response helpers remain in ApiErrors
};

} // namespace api
} // namespace ahs
