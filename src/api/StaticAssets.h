#ifndef AHS_API_STATIC_ASSETS_H
#define AHS_API_STATIC_ASSETS_H

#include <optional>
#include <string>

namespace ahs {
namespace api {

// Phase 21 dashboard asset loader.
//
// The dashboard is a static, dependency-free web application
// (HTML/CSS/JS) that consumes the Phase 20 REST API over HTTP.  The
// API server hosts the dashboard files so the user opens a single
// endpoint (http://127.0.0.1:8080/) instead of running a second
// web server.  This is a backward-compatible Phase 20 extension:
// the existing /health and /experiments contracts are unchanged.
//
// Only a fixed whitelist of dashboard files may be served.  No
// user-supplied path is ever read from disk, so path traversal or
// arbitrary file disclosure is not possible.

struct StaticAsset {
    std::string body;
    std::string contentType;
};

// Returns the dashboard asset for `relativeName` (for example
// "index.html" or "js/model.js"), or nullopt when the name is not on
// the whitelist or the file cannot be read.
std::optional<StaticAsset> loadDashboardAsset(const std::string& relativeName);

} // namespace api
} // namespace ahs

#endif // AHS_API_STATIC_ASSETS_H