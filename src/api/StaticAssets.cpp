#include "StaticAssets.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include "../core/ExecutablePath.h"

#ifndef AHS_RTOS_SOURCE_DIR
#error "AHS_RTOS_SOURCE_DIR must be defined"
#endif

namespace ahs {
namespace api {

namespace {

// Dashboard files that may be served, mapped to their content type.
const std::map<std::string, std::string>& assetWhitelist() {
    static const std::map<std::string, std::string> whitelist = {
        {"index.html", "text/html; charset=utf-8"},
        {"styles.css", "text/css; charset=utf-8"},
        {"js/client.js", "application/javascript; charset=utf-8"},
        {"js/model.js", "application/javascript; charset=utf-8"},
        {"js/render.js", "application/javascript; charset=utf-8"},
        {"js/main.js", "application/javascript; charset=utf-8"},
        {"js/benchmark.js", "application/javascript; charset=utf-8"},
        {"js/reproducibility.js", "application/javascript; charset=utf-8"},
        {"js/live-work.js", "application/javascript; charset=utf-8"},
    };
    return whitelist;
}

// Upper bound for any served asset: the dashboard is a few small
// files; anything larger is treated as an error.
constexpr std::size_t kMaxAssetBytes = 4 * 1024 * 1024;

} // namespace

std::optional<StaticAsset> loadDashboardAsset(const std::string& relativeName) {
    const auto contentType = assetWhitelist().find(relativeName);
    if (contentType == assetWhitelist().end()) {
        return std::nullopt;
    }

    const std::string installedPath = "dashboard/" + relativeName;
    std::ifstream input;
    bool installed = false;
    if (const auto directory = ahs::executableDirectory(); !directory.empty()) {
        installed = std::filesystem::exists(directory / "dashboard/index.html");
        if (installed) input.open(directory / installedPath, std::ios::binary);
    }
    if (!installed) input.open(std::filesystem::path(AHS_RTOS_SOURCE_DIR) / installedPath, std::ios::binary);
    if (!input) {
        return std::nullopt;
    }
    input.seekg(0, std::ios::end);
    const std::streamoff length = input.tellg();
    if (length < 0 || static_cast<std::size_t>(length) > kMaxAssetBytes) {
        return std::nullopt;
    }
    input.seekg(0, std::ios::beg);

    StaticAsset asset;
    asset.body.resize(static_cast<std::size_t>(length));
    if (length > 0 &&
        !input.read(&asset.body[0], static_cast<std::streamsize>(length))) {
        return std::nullopt;
    }
    asset.contentType = contentType->second;
    return asset;
}

} // namespace api
} // namespace ahs
