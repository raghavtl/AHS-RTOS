#include <winsock2.h>
#include <ws2tcpip.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "ApiErrors.h"
#include "HttpServer.h"

namespace ahs {
namespace api {

namespace {

constexpr std::size_t kReadChunkBytes = 4096;
constexpr std::size_t kBodyChunkBytes = 8192;

const char* reasonPhrase(int status) {
    switch (status) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 408: return "Request Timeout";
        case 411: return "Length Required";
        case 413: return "Payload Too Large";
        case 415: return "Unsupported Media Type";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        default: return "Unknown";
    }
}

std::string trimAscii(std::string value) {
    std::size_t begin = 0;
    while (begin < value.size() &&
           (value[begin] == ' ' || value[begin] == '\t')) {
        ++begin;
    }
    std::size_t end = value.size();
    while (end > begin && (value[end - 1] == ' ' || value[end - 1] == '\t')) {
        --end;
    }
    return value.substr(begin, end - begin);
}

std::string asciiLower(std::string value) {
    for (char& c : value) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return value;
}

bool isValidHeaderName(const std::string& name) {
    if (name.empty()) {
        return false;
    }
    for (const char c : name) {
        const bool alpha = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        const bool digit = c >= '0' && c <= '9';
        if (!alpha && !digit && c != '-' && c != '_') {
            return false;
        }
    }
    return true;
}

bool isVisibleAscii(char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    return u >= 0x21 && u <= 0x7E;
}

struct HttpTransportError {
    int status = 400;
    std::string code;
    std::string message;
};

bool sendAll(SOCKET client, const char* data, std::size_t length) {
    std::size_t sent = 0;
    int zeroRetries = 0;
    constexpr int kMaxZeroRetries = 10;
    while (sent < length) {
        const int chunk = static_cast<int>(std::min(
            length - sent,
            static_cast<std::size_t>(std::numeric_limits<int>::max())));
        const int rc = send(client, data + sent, chunk, 0);
        if (rc == SOCKET_ERROR) {
            return false;
        }
        if (rc == 0) {
            if (++zeroRetries >= kMaxZeroRetries) {
                return false;
            }
            continue;
        }
        zeroRetries = 0;
        sent += static_cast<std::size_t>(rc);
    }
    return true;
}

void sendResponse(SOCKET client, const HttpResponse& response) {
    const char* phrase = reasonPhrase(response.status);
    if (!response.reason.empty()) {
        phrase = response.reason.c_str();
    }
    std::string head =
        "HTTP/1.1 " + std::to_string(response.status) + " " + phrase + "\r\n";
    for (const auto& entry : response.headers) {
        head += entry.first + ": " + entry.second + "\r\n";
    }
    head += "Content-Length: " + std::to_string(response.body.size()) + "\r\n";
    head += "Connection: close\r\n";
    head += "Server: AHS-RTOS-API\r\n";
    head += "\r\n";
    sendAll(client, head.data(), head.size());
    if (!response.body.empty()) {
        sendAll(client, response.body.data(), response.body.size());
    }
}

void sendTransportError(SOCKET client, const HttpTransportError& error) {
    sendResponse(
        client, errorResponse(makeApiError(
                    error.status, error.code, "http", error.message, "")));
}

/*
 * Parses the request line and header block. Returns false and fills
 * `error` on any protocol violation.
 */
bool parseHead(const std::string& head, HttpRequest& request,
               HttpTransportError& error) {
    const std::size_t lineEnd = head.find("\r\n");
    if (lineEnd == std::string::npos) {
        error = {400, "bad_request", "Malformed request."};
        return false;
    }
    const std::string requestLine = head.substr(0, lineEnd);
    for (const char c : requestLine) {
        if (!isVisibleAscii(c) && c != ' ') {
            error = {400, "bad_request", "Malformed request line."};
            return false;
        }
    }

    const std::size_t firstSpace = requestLine.find(' ');
    const std::size_t secondSpace =
        firstSpace == std::string::npos
            ? std::string::npos
            : requestLine.find(' ', firstSpace + 1);
    if (firstSpace == std::string::npos || secondSpace == std::string::npos ||
        requestLine.find(' ', secondSpace + 1) != std::string::npos) {
        error = {400, "bad_request", "Malformed request line."};
        return false;
    }

    request.rawMethod = requestLine.substr(0, firstSpace);
    request.target =
        requestLine.substr(firstSpace + 1, secondSpace - firstSpace - 1);
    request.version = requestLine.substr(secondSpace + 1);

    if (request.rawMethod == "GET") {
        request.method = HttpMethod::GET;
    } else if (request.rawMethod == "POST") {
        request.method = HttpMethod::POST;
    } else {
        request.method = HttpMethod::UNKNOWN;
    }

    if (request.version != "HTTP/1.1") {
        error = {400, "bad_request",
                 "Only HTTP/1.1 requests are supported."};
        return false;
    }

    if (request.target.empty() || request.target[0] != '/') {
        error = {400, "bad_request", "Malformed request target."};
        return false;
    }
    for (const char c : request.target) {
        if (!isVisibleAscii(c)) {
            error = {400, "bad_request", "Malformed request target."};
            return false;
        }
    }
    const std::size_t query = request.target.find('?');
    if (query != std::string::npos) {
        request.target.resize(query);
    }

    std::size_t position = lineEnd + 2;
    while (position < head.size()) {
        const std::size_t next =
            head.find("\r\n", position);
        const std::string line =
            head.substr(position,
                        (next == std::string::npos ? head.size() : next) -
                            position);
        position = next == std::string::npos ? head.size() : next + 2;
        if (line.empty()) {
            continue;
        }
        if (line[0] == ' ' || line[0] == '\t') {
            error = {400, "bad_request",
                     "Obsolete folded header lines are not supported."};
            return false;
        }
        for (const char c : line) {
            if (c < 0x20 || c == 0x7F) {
                error = {400, "bad_request", "Malformed header line."};
                return false;
            }
        }
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) {
            error = {400, "bad_request", "Malformed header line."};
            return false;
        }
        const std::string name = trimAscii(line.substr(0, colon));
        const std::string value = trimAscii(line.substr(colon + 1));
        if (!isValidHeaderName(name)) {
            error = {400, "bad_request", "Invalid header name."};
            return false;
        }
        const std::string lowerName = asciiLower(name);
        if (lowerName == "content-length" &&
            request.headers.count("content-length") != 0 &&
            request.headers.at("content-length") != value) {
            error = {400, "bad_request",
                     "Conflicting Content-Length headers."};
            return false;
        }
        request.headers[lowerName] = value;
    }

    if (request.headers.count("transfer-encoding") != 0) {
        error = {400, "bad_request",
                 "Transfer-Encoding is not supported by this server."};
        return false;
    }
    return true;
}

/*
 * Reads the request body for POST requests. Returns false and fills
 * `error` on any protocol violation.
 */
bool readBody(SOCKET client, const std::string& buffered,
              std::size_t headerEnd, const HttpRequest& request,
              std::string& body, HttpTransportError& error,
              std::size_t maxBodyBytes) {
    if (request.method != HttpMethod::POST) {
        return true;
    }
    const auto it = request.headers.find("content-length");
    if (it == request.headers.end()) {
        error = {411, "length_required",
                 "A Content-Length header is required for POST requests."};
        return false;
    }
    const std::string& value = it->second;
    if (value.empty()) {
        error = {400, "bad_request", "Invalid Content-Length header."};
        return false;
    }
    std::size_t length = 0;
    for (const char c : value) {
        if (c < '0' || c > '9') {
            error = {400, "bad_request", "Invalid Content-Length header."};
            return false;
        }
        const std::size_t digit = static_cast<std::size_t>(c - '0');
        if (length > (maxBodyBytes - digit) / 10) {
            error = {413, "payload_too_large",
                     "Request body exceeds " +
                         std::to_string(maxBodyBytes) + " bytes."};
            return false;
        }
        length = length * 10 + digit;
    }
    body = buffered.substr(headerEnd + 4);
    if (body.size() > length) {
        body.resize(length);
    }
    char chunk[kBodyChunkBytes];
    while (body.size() < length) {
        const std::size_t want = std::min(
            length - body.size(), static_cast<std::size_t>(sizeof(chunk)));
        const int rc = recv(client, chunk, static_cast<int>(want), 0);
        if (rc == 0) {
            return false;  // peer closed mid-body; nothing to reply to
        }
        if (rc == SOCKET_ERROR) {
            if (WSAGetLastError() == WSAETIMEDOUT) {
                error = {408, "request_timeout",
                         "Receive timeout while reading the request body."};
            }
            return false;
        }
        body.append(chunk, static_cast<std::size_t>(rc));
    }
    return true;
}

} // namespace

struct HttpServer::Impl {
    explicit Impl(Settings settingsValue)
        : settings(std::move(settingsValue)) {}

    Settings settings;
    Handler handler;
    SOCKET listenSocket = INVALID_SOCKET;
    std::uint16_t boundPortValue = 0;
    std::atomic<bool> running{false};
    std::mutex clientMutex;
    static constexpr std::size_t kWorkerCount = 4;
    std::array<SOCKET, kWorkerCount> clients{};
    std::array<std::thread, kWorkerCount> workers;

    void acceptLoop(std::size_t worker) {
        while (running) {
            sockaddr_in clientAddress{};
            int addressLength = sizeof(clientAddress);
            const SOCKET client = accept(
                listenSocket,
                reinterpret_cast<sockaddr*>(&clientAddress),
                &addressLength);
            if (client == INVALID_SOCKET) {
                // The listening socket was closed by stop(); re-check.
                continue;
            }
            {
                std::lock_guard<std::mutex> lock(clientMutex);
                if (!running) {
                    closesocket(client);
                    return;
                }
                clients[worker] = client;
            }
            try {
                handleConnection(client);
            } catch (...) {
                // Release the connection even if transport processing fails.
            }
            {
                std::lock_guard<std::mutex> lock(clientMutex);
                closesocket(client);
                clients[worker] = INVALID_SOCKET;
            }
        }
    }

    void handleConnection(SOCKET client) const {
        const int timeoutMs = settings.receiveTimeoutSeconds * 1000;
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&timeoutMs),
                   sizeof(timeoutMs));
        setsockopt(client, SOL_SOCKET, SO_SNDTIMEO,
                   reinterpret_cast<const char*>(&timeoutMs),
                   sizeof(timeoutMs));

        std::string buffer;
        std::size_t headerEnd = std::string::npos;
        while ((headerEnd = buffer.find("\r\n\r\n")) == std::string::npos) {
            if (buffer.size() > settings.maxHeaderBytes) {
                sendTransportError(
                    client,
                    {431, "header_too_large",
                     "Request header block exceeds " +
                         std::to_string(settings.maxHeaderBytes) +
                         " bytes."});
                return;
            }
            char chunk[kReadChunkBytes];
            const int rc = recv(client, chunk, sizeof(chunk), 0);
            if (rc == 0) {
                return;
            }
            if (rc == SOCKET_ERROR) {
                if (WSAGetLastError() == WSAETIMEDOUT) {
                    sendTransportError(
                        client,
                        {408, "request_timeout",
                         "Receive timeout while reading the request "
                         "headers."});
                }
                return;
            }
            buffer.append(chunk, static_cast<std::size_t>(rc));
        }

        if (headerEnd > settings.maxHeaderBytes) {
            sendTransportError(client, {431, "header_too_large", "Request header block is too large."});
            return;
        }

        HttpRequest request;
        HttpTransportError error;
        if (!parseHead(buffer.substr(0, headerEnd), request, error)) {
            sendTransportError(client, error);
            return;
        }
        std::string body;
        if (!readBody(client, buffer, headerEnd, request, body, error,
                      settings.maxBodyBytes)) {
            if (error.status != 0 && !error.code.empty()) {
                sendTransportError(client, error);
            }
            return;
        }
        request.body = std::move(body);

        HttpResponse response;
        try {
            response = handler(request);
        } catch (...) {
            response = errorResponse(makeApiError(
                500, "internal_error", "internal",
                "The server failed to process the request.", ""));
        }
        sendResponse(client, response);
    }
};

HttpServer::HttpServer(Settings settings)
    : impl_(std::make_unique<Impl>(std::move(settings))) {}

HttpServer::~HttpServer() { stop(); }

bool HttpServer::start(const Handler& handler, std::string& error) {
    if (impl_->running) {
        error = "The server is already running.";
        return false;
    }

    WSADATA wsaData;
    const int startup = WSAStartup(MAKEWORD(2, 2), &wsaData);
    if (startup != 0) {
        error = "WSAStartup failed (" + std::to_string(startup) + ").";
        return false;
    }

    const SOCKET listenSocket =
        socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSocket == INVALID_SOCKET) {
        error = "socket failed (" + std::to_string(WSAGetLastError()) + ").";
        WSACleanup();
        return false;
    }
    const int reuse = 1;
    setsockopt(listenSocket, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(impl_->settings.port);
    if (inet_pton(AF_INET, impl_->settings.address.c_str(),
                  &address.sin_addr) != 1) {
        error = "Invalid listen address: '" + impl_->settings.address + "'.";
        closesocket(listenSocket);
        WSACleanup();
        return false;
    }
    if (bind(listenSocket, reinterpret_cast<sockaddr*>(&address),
             sizeof(address)) == SOCKET_ERROR) {
        error = "bind failed (" + std::to_string(WSAGetLastError()) +
                "); the address may already be in use.";
        closesocket(listenSocket);
        WSACleanup();
        return false;
    }
    if (listen(listenSocket, SOMAXCONN) == SOCKET_ERROR) {
        error = "listen failed (" + std::to_string(WSAGetLastError()) + ").";
        closesocket(listenSocket);
        WSACleanup();
        return false;
    }
    sockaddr_in boundAddress{};
    int boundLength = sizeof(boundAddress);
    if (getsockname(listenSocket,
                    reinterpret_cast<sockaddr*>(&boundAddress),
                    &boundLength) == 0) {
        impl_->boundPortValue = ntohs(boundAddress.sin_port);
    }

    impl_->listenSocket = listenSocket;
    impl_->handler = handler;
    impl_->clients.fill(INVALID_SOCKET);
    impl_->running = true;
    try {
        for (std::size_t i = 0; i < impl_->workers.size(); ++i) {
            impl_->workers[i] = std::thread([this, i]() { impl_->acceptLoop(i); });
        }
    } catch (...) {
        stop();
        error = "Could not start the HTTP workers.";
        return false;
    }
    return true;
}

std::uint16_t HttpServer::boundPort() const {
    return impl_->boundPortValue;
}

bool HttpServer::running() const {
    return impl_->running.load();
}

void HttpServer::stop() {
    if (!impl_->running.exchange(false)) {
        return;
    }
    closesocket(impl_->listenSocket);
    {
        std::lock_guard<std::mutex> lock(impl_->clientMutex);
        for (const SOCKET client : impl_->clients) {
            if (client != INVALID_SOCKET) {
                shutdown(client, SD_BOTH);
            }
        }
    }
    for (auto& worker : impl_->workers) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    impl_->listenSocket = INVALID_SOCKET;
    impl_->boundPortValue = 0;
    WSACleanup();
}

} // namespace api
} // namespace ahs