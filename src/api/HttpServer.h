#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace ahs {
namespace api {

/*
 * Phase 20 minimal HTTP/1.1 server.
 *
 * A dependency-free HTTP server built directly on platform sockets.
 * Behavior is deliberately small
 * and deterministic:
 *
 *   - binds the loopback address (never exposed outside the host),
 *   - serves exactly one request per connection with `Connection: close`,
 *   - imposes a 16 KiB header block limit and an 8 MiB body limit,
 *   - requires HTTP/1.1 and explicit Content-Length on POST requests
 *     (Transfer-Encoding / chunked framing is rejected),
 *   - terminates a stalled client after a receive timeout.
 *   - accepts a bounded number of simultaneous connections while serializing
 *     application dispatch.
 *
 * Security/robustness properties: no file access, no allocations derived
 * from untrusted lengths, strict request-target and header validation,
 * and a bound receive timeout so a hostile client cannot hold a worker.
 */
enum class HttpMethod { GET, POST, UNKNOWN };

struct HttpRequest {
    HttpMethod method = HttpMethod::UNKNOWN;
    std::string rawMethod;   // verbatim token from the request line
    std::string target;      // path only (query string stripped)
    std::string version;     // "HTTP/1.1"
    std::map<std::string, std::string> headers;  // lower-case names
    std::string body;        // exactly the declared Content-Length bytes
};

struct HttpResponse {
    int status = 200;
    std::string reason;                 // empty = derived from the status
    std::map<std::string, std::string> headers;
    std::string body;
};

class HttpServer {
public:
    using Handler = std::function<HttpResponse(const HttpRequest&)>;

    struct Settings {
        std::string address = "127.0.0.1";
        std::uint16_t port = 8080;      // 0 = ask the OS for a free port
        std::size_t maxHeaderBytes = 16 * 1024;
        std::size_t maxBodyBytes = 8 * 1024 * 1024;
        int receiveTimeoutSeconds = 10;
    };

    explicit HttpServer(Settings settings);
    ~HttpServer();

    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

    /*
     * Binds the configured address, starts listening, and launches the
     * accept loop on an internal thread. Returns false (with `error`)
     * when the socket cannot be created or bound; the server is then not
     * running and may be retried.
     */
    [[nodiscard]] bool start(const Handler& handler, std::string& error);

    // Actual bound port; meaningful only after a successful start().
    [[nodiscard]] std::uint16_t boundPort() const;

    [[nodiscard]] bool running() const;

    /*
     * Stops the server: unblocks the accept loop and any in-flight
     * receive, joins the accept thread, and closes the listening socket.
     * Idempotent; safe to call from any thread other than the accept
     * loop thread itself.
     */
    void stop();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace api
} // namespace ahs
