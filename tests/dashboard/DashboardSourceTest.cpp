#include <gtest/gtest.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// Phase 21 source-contract tests.
//
// The dashboard lives in the git repository under dashboard/.  These tests
// pin the parts the server and the browser experience depend on:
//   * every asset the StaticAssets whitelist can serve exists on disk;
//   * the index.html exposes stable section anchors the renderer needs;
//   * the JS loads the modules in dependency order and references the API
//     endpoints;
//   * no hard-coded reference values (the dashboard must never embed the
//     expected numbers of the basic workload, e.g. workflow completions
//     15/11/22 or utilization 1.36333);
//   * every view has an explicit empty/error marker so a missing section
//     is visible rather than silently blank.
// -----------------------------------------------------------------------------

namespace ahs {
namespace dashboard {
namespace {

std::string sourceRoot() {
#ifdef AHS_RTOS_SOURCE_DIR
    return AHS_RTOS_SOURCE_DIR;
#else
    return ".";
#endif
}

std::string dashboardDir() {
    return sourceRoot() + "/dashboard";
}

std::string readFile(const std::string& path) {
    std::ifstream stream(path, std::ios::binary);
    std::stringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

class DashboardSourceTest : public ::testing::Test {
protected:
    std::string index_;
    std::string styles_;
    std::string clientJs_;
    std::string modelJs_;
    std::string renderJs_;
    std::string mainJs_;

    void SetUp() override {
        index_ = readFile(dashboardDir() + "/index.html");
        styles_ = readFile(dashboardDir() + "/styles.css");
        clientJs_ = readFile(dashboardDir() + "/js/client.js");
        modelJs_ = readFile(dashboardDir() + "/js/model.js");
        renderJs_ = readFile(dashboardDir() + "/js/render.js");
        mainJs_ = readFile(dashboardDir() + "/js/main.js");
    }
};

TEST_F(DashboardSourceTest, AllWhitelistedAssetsExist) {
    const char* assets[] = {
        "index.html",
        "styles.css",
        "js/client.js",
        "js/model.js",
        "js/render.js",
        "js/main.js",
    };
    for (const char* asset : assets) {
        std::ifstream stream(dashboardDir() + "/" + asset,
                             std::ios::binary);
        ASSERT_TRUE(stream.good())
            << "whitelisted asset missing: dashboard/" << asset;
    }
}

TEST_F(DashboardSourceTest, IndexLoadsModulesInDependencyOrder) {
    const std::size_t client = index_.find("/assets/js/client.js");
    const std::size_t model = index_.find("/assets/js/model.js");
    const std::size_t render = index_.find("/assets/js/render.js");
    const std::size_t main = index_.find("/assets/js/main.js");
    ASSERT_NE(std::string::npos, client);
    ASSERT_NE(std::string::npos, model);
    ASSERT_NE(std::string::npos, render);
    ASSERT_NE(std::string::npos, main);
    EXPECT_LT(client, model);
    EXPECT_LT(model, render);
    EXPECT_LT(render, main);
}

TEST_F(DashboardSourceTest, EveryViewSectionHasAStableAnchor) {
    const char* anchors[] = {
        "view-overview", "view-tasks", "view-timeline", "view-cores",
        "view-utilization", "view-deadlines", "view-analysis",
        "view-scheduling",
        "view-migration", "view-summary",
    };
    for (const char* anchor : anchors) {
        EXPECT_TRUE(contains(index_, std::string("id=\"") + anchor + "\""))
            << "index.html is missing section anchor: " << anchor;
    }
}

TEST_F(DashboardSourceTest, ExperimentFormControlsExist) {
    EXPECT_TRUE(contains(index_, "input-workload"));
    EXPECT_TRUE(contains(index_, "input-scheduler"));
    EXPECT_TRUE(contains(index_, "input-cores"));
    EXPECT_TRUE(contains(index_, "btn-run"));
    EXPECT_TRUE(contains(index_, "experiment-form"));
}

TEST_F(DashboardSourceTest, CatalogDrivesThePublicSchedulerSurface) {
    // The user-facing scheduler list must come from the engine catalog:
    // client.js fetches GET /schedulers, model.js mirrors it, main.js
    // rebuilds the selects from it, and index.html defaults to automatic selection.
    EXPECT_TRUE(contains(clientJs_, "/schedulers"))
        << "client.js must call GET /schedulers";
    EXPECT_TRUE(contains(modelJs_, "refreshSchedulers"))
        << "model.js must accept a server catalog";
    EXPECT_TRUE(contains(modelJs_, "\"edf\""))
        << "model.js must know the EDF public id";
    EXPECT_FALSE(contains(modelJs_, "{ id: \"phase17\""))
        << "phase aliases must not be part of the public catalog";
    EXPECT_TRUE(contains(mainJs_, "refreshSchedulerCatalogFromServer"))
        << "main.js must bootstrap the catalog from the server";
    EXPECT_TRUE(contains(index_, "value=\"edf\""))
        << "index.html must offer EDF";
    EXPECT_FALSE(contains(index_, "Phase 13"))
        << "index.html must not advertise legacy phase ids";
}

TEST_F(DashboardSourceTest, ClientReferencesTheRealEndpoints) {
    EXPECT_TRUE(contains(clientJs_, "/health"))
        << "client.js must call GET /health";
    EXPECT_TRUE(contains(clientJs_, "/experiments"))
        << "client.js must call POST /experiments";
    EXPECT_TRUE(contains(clientJs_, "AbortController")) <<
        "client.js must bound request time";
}

TEST_F(DashboardSourceTest, MainEvaluatesTheExplicitWorkloadBeforeAutomaticExecution) {
    EXPECT_TRUE(contains(mainJs_, "checkHealth"));
    EXPECT_TRUE(contains(mainJs_, "runExperiment"));
    EXPECT_TRUE(contains(mainJs_, "window.__inlineWorkload.slice()"))
        << "main.js must submit the explicit inline workload";
    EXPECT_FALSE(contains(mainJs_, "basic_workload.txt"))
        << "main.js must not substitute demo workload tasks";
    EXPECT_TRUE(contains(mainJs_, "getSchedulers"))
        << "main.js must fetch the scheduler catalog from the server";
    EXPECT_TRUE(contains(index_, "value=\"auto\" selected"));
    EXPECT_TRUE(contains(mainJs_, "evaluateSchedulers"));
    EXPECT_TRUE(contains(mainJs_, "postExperiment"))
        << "main.js must drive the experiment via the API client";
}

TEST_F(DashboardSourceTest, NoHardCodedReferenceValues) {
    // Dashboard numbers must come from the API response only.  The exact
    // distinctive reference values of the phase17/basic_workload run
    // (workload utilization 1.36333, G-EDF bound 1.45) must not appear
    // as literals anywhere in the page or the JS modules.
    const char* forbidden[] = {
        "1.36333", "1.45",
    };
    const char* files[] = {
        "index.html",
        "js/client.js", "js/model.js", "js/render.js", "js/main.js",
    };
    for (const char* file : files) {
        const std::string content = readFile(dashboardDir() + "/" + file);
        for (const char* literal : forbidden) {
            EXPECT_FALSE(contains(content, literal))
                << file << " embeds a hard-coded reference value: "
                << literal;
        }
    }
}

TEST_F(DashboardSourceTest, ViewsDeclareEmptyAndErrorMarkers) {
    // Renderers must announce EMPTY/NO-* states instead of blank panels;
    // the controller must announce ERROR and LOADING states.
    EXPECT_TRUE(contains(modelJs_, "N/A"));
    EXPECT_TRUE(contains(renderJs_, "empty-note"));
    EXPECT_TRUE(contains(renderJs_, "EMPTY WORKLOAD"));
    EXPECT_TRUE(contains(renderJs_, "NO TIMELINE"));
    EXPECT_TRUE(contains(renderJs_, "NO CORES"));
    EXPECT_TRUE(contains(renderJs_, "NO UTILIZATION"));
    EXPECT_TRUE(contains(renderJs_, "NO DEADLINES"));
    EXPECT_TRUE(contains(renderJs_, "ZERO"));
    EXPECT_TRUE(contains(mainJs_, "loading"));
    EXPECT_TRUE(contains(mainJs_, "error"));
    EXPECT_TRUE(contains(mainJs_, "empty"));
    EXPECT_TRUE(contains(mainJs_, "success"));
}

TEST_F(DashboardSourceTest, XssSafeRendering) {
    // Any text injected from the API goes through textContent; the
    // renderer must never assign innerHTML (clearing a container with an
    // empty string in the controller is fine, data injection is not).
    EXPECT_TRUE(contains(renderJs_, "textContent"));
    EXPECT_FALSE(contains(renderJs_, "innerHTML ="));
}

TEST_F(DashboardSourceTest, UtilSectionReadsRealFields) {
    // The utilization view must be fed by per-core busy/idle and the
    // engine's capacity numbers — not by fabricated percentages.
    EXPECT_TRUE(contains(modelJs_, "capacity_utilization"));
    EXPECT_TRUE(contains(modelJs_, "per_core"));
    EXPECT_TRUE(contains(modelJs_, "cpu_busy_time"));
}

TEST_F(DashboardSourceTest, TimelineUsesCompletionsFromTheEngine) {
    EXPECT_TRUE(contains(modelJs_, "completions"))
        << "timeline completion markers must come from execution.completions";
    EXPECT_TRUE(contains(renderJs_, "timeline-marker"));
    EXPECT_TRUE(contains(renderJs_, "T\" + c.taskId"))
        << "completion markers must label the engine task id";
}

TEST_F(DashboardSourceTest, TimelineReplayIsDataDriven) {
    // The live/animated replay must be an honest presentation of the
    // real result: playhead + reveal driven by engine values only.
    EXPECT_TRUE(contains(renderJs_, "timeline-playhead"));
    EXPECT_TRUE(contains(readFile(dashboardDir() + "/index.html"), "btn-replay"));
    EXPECT_TRUE(contains(renderJs_, "requestAnimationFrame"));
    EXPECT_FALSE(contains(renderJs_, "Math.random"))
        << "animation must never use randomness";
    EXPECT_FALSE(contains(renderJs_, "T1=15"))
        << "replay caption must be built from the response, not literals";
    EXPECT_TRUE(contains(mainJs_, "startReplay"))
        << "a new result must trigger the replay once";
}

TEST_F(DashboardSourceTest, RendererNeverReferencesBareGlobals) {
    // render.js runs in its own scope: everything from the model must be
    // accessed through the M. namespace (bare NA/WINDOW globals would
    // throw in a real browser).
    EXPECT_FALSE(contains(renderJs_, "=== NA"));
    EXPECT_FALSE(contains(renderJs_, "!== NA"));
    EXPECT_FALSE(contains(renderJs_, "=== WINDOW"));
    EXPECT_FALSE(contains(renderJs_, "!== WINDOW"));
}

TEST_F(DashboardSourceTest, SummarySectionCarriesConsistencyChecks) {
    EXPECT_TRUE(contains(modelJs_, "checksPassed"))
        << "model.js must produce presentational consistency checks";
    EXPECT_TRUE(contains(renderJs_, "Consistency"))
        << "render.js must surface the checks in the summary view";
}

} // namespace
} // namespace dashboard
} // namespace ahs
