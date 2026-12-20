#pragma once

#include <atomic>
#include <string>

#include "../application/ExperimentService.h"
#include "../benchmark/BenchmarkStore.h"
#include "../reproducibility/ExperimentStore.h"
#include "BenchmarkRequestMapper.h"
#include "BenchmarkResponseMapper.h"
#include "HttpServer.h"
#include "RequestMapper.h"
#include "ResponseMapper.h"

namespace ahs {
namespace api {

/*
 * Phase 20 routing layer (with the Phase 21 dashboard host).
 *
 * The experiment API surface is deliberately minimal:
 *
 *   GET  /health       -> 200 {"status":"ok"}
 *   GET  /schedulers   -> 200 {"schedulers":[{"id":..,"name":..},...]}
 *   POST /experiments  -> 200 (Phase 18 JSON) | 400/500 error envelope
 *
 * The Phase 21 dashboard is hosted by the same server, so a single
 * endpoint serves the whole system (backward-compatible extension):
 *
 *   GET  /                -> 200 dashboard page (HTML)
 *   GET  /assets/<name>   -> 200 dashboard asset (CSS/JS), whitelist only
 *
 * Phase 23 benchmark service (reproducible, engine-backed):
 *
 *   GET  /benchmarks/profiles        -> 200 {profiles:[...]}
 *   POST /benchmarks                 -> 200 dataset | 400/500 envelope
 *   GET  /benchmarks                 -> 200 {benchmarks:[...]}
 *   GET  /benchmarks/{id}            -> 200 manifest+summary | 404
 *   GET  /benchmarks/{id}/summary    -> 200 summary.json | 404
 *   GET  /benchmarks/{id}/raw        -> 200 raw_results.json | 404
 *   GET  /benchmarks/{id}/csv        -> 200 dataset.csv | 404
 *   POST /benchmarks/{id}/replay     -> 200 reproducibility report | 404/400
 *
 * Phase 24 reproducibility & integrity (research-level):
 *
 *   GET  /version                    -> 200 {projectVersion, gitCommit, buildType, compiler, cppStandard, os, schemaVersion}
 *   GET  /experiments                -> 200 {experiments:[id,...], count}
 *   GET  /experiments/{id}           -> 200 manifest | 404/500
 *   GET  /experiments/{id}/manifest  -> 200 manifest | 404/500
 *   GET  /experiments/{id}/request   -> 200 request.json | 404/500
 *   GET  /experiments/{id}/result    -> 200 result.json (Phase18) | 404/500
 *   POST /experiments/{id}/replay    -> 200 {identical, diff, validation} | 404/500
 *   POST /experiments/validate       -> 200 {valid, errors} | 400 malformed_json (validates arbitrary result JSON)
 *
 * Everything else is 404; a known path with the wrong method is 405 with
 * an Allow header. POST bodies must be JSON with Content-Type
 * application/json (415 otherwise); malformed JSON is 400 malformed_json.
 */
class ApiController {
public:
    ApiController(const ahs::app::ExperimentService& service,
                  const RequestMapper& mapper,
                  std::size_t firstExperimentNumber = 1,
                  std::string benchmarkStoreBaseDir = "benchmark_results",
                  std::string experimentStoreBaseDir = "experiments");

    [[nodiscard]] HttpResponse handle(const HttpRequest& request) const;

private:
    [[nodiscard]] HttpResponse handleExperiment(
        const HttpRequest& request) const;
    [[nodiscard]] HttpResponse health() const;
    [[nodiscard]] HttpResponse schedulers() const;
    [[nodiscard]] HttpResponse dashboardPage() const;
    [[nodiscard]] HttpResponse dashboardAsset(const HttpRequest& request) const;
    [[nodiscard]] std::string nextExperimentId() const;
    // Phase 23 benchmark handlers
    [[nodiscard]] HttpResponse handleBenchmarkCreate(const HttpRequest& request) const;
    [[nodiscard]] HttpResponse handleBenchmarkProfiles(const HttpRequest& request) const;
    [[nodiscard]] HttpResponse handleBenchmarkList(const HttpRequest& request) const;
    [[nodiscard]] HttpResponse handleBenchmarkGet(const HttpRequest& request, const std::string& id) const;
    [[nodiscard]] HttpResponse handleBenchmarkSummary(const HttpRequest& request, const std::string& id) const;
    [[nodiscard]] HttpResponse handleBenchmarkRaw(const HttpRequest& request, const std::string& id) const;
    [[nodiscard]] HttpResponse handleBenchmarkCsv(const HttpRequest& request, const std::string& id) const;
    [[nodiscard]] HttpResponse handleBenchmarkReplay(const HttpRequest& request, const std::string& id) const;
    [[nodiscard]] bool isBenchmarkIdValid(const std::string& id) const;
    // Phase 24 reproducibility handlers
    [[nodiscard]] HttpResponse handleVersion(const HttpRequest& request) const;
    [[nodiscard]] HttpResponse handleExperimentList(const HttpRequest& request) const;
    [[nodiscard]] HttpResponse handleExperimentGet(const HttpRequest& request, const std::string& id) const;
    [[nodiscard]] HttpResponse handleExperimentManifest(const HttpRequest& request, const std::string& id) const;
    [[nodiscard]] HttpResponse handleExperimentRequest(const HttpRequest& request, const std::string& id) const;
    [[nodiscard]] HttpResponse handleExperimentResult(const HttpRequest& request, const std::string& id) const;
    [[nodiscard]] HttpResponse handleExperimentReplay(const HttpRequest& request, const std::string& id) const;
    [[nodiscard]] HttpResponse handleExperimentValidate(const HttpRequest& request) const;
    [[nodiscard]] bool isExperimentIdValid(const std::string& id) const;

    const ahs::app::ExperimentService& service_;
    RequestMapper mapper_;
    ResponseMapper responses_;
    BenchmarkRequestMapper benchmarkMapper_;
    BenchmarkResponseMapper benchmarkResponder_;
    ahs::benchmark::BenchmarkStore benchmarkStore_;
    ahs::reproducibility::ExperimentStore experimentStore_;
    mutable std::atomic<std::size_t> experimentCounter_;
};

} // namespace api
} // namespace ahs