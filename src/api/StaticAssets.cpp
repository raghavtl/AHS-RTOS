#include "StaticAssets.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <filesystem>
#include <fstream>
#include <map>
#include <string>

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

    std::ifstream input;
#ifdef _WIN32
    wchar_t executable[32768];
    const DWORD executableLength = GetModuleFileNameW(nullptr, executable,
        static_cast<DWORD>(sizeof(executable) / sizeof(executable[0])));
    if (executableLength > 0 && executableLength < sizeof(executable) / sizeof(executable[0])) {
        const auto directory = std::filesystem::path(executable).parent_path();
        input.open(directory / "dashboard" / relativeName, std::ios::binary);
    }
#endif
    if (!input.is_open()) {
        input.open(std::filesystem::path(AHS_RTOS_SOURCE_DIR) / "dashboard" / relativeName,
                   std::ios::binary);
    }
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