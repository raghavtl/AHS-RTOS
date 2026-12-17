#pragma once

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace ahs::net {

#ifdef _WIN32
using Socket = SOCKET;
using SocketLength = int;
inline constexpr Socket invalidSocket = INVALID_SOCKET;
inline int initialize() {
    WSADATA data{};
    return WSAStartup(MAKEWORD(2, 2), &data);
}
inline void cleanup() { WSACleanup(); }
inline int lastError() { return WSAGetLastError(); }
inline bool timedOut() { return lastError() == WSAETIMEDOUT; }
inline void closeSocket(Socket socket) { closesocket(socket); }
inline void shutdownSocket(Socket socket) { shutdown(socket, SD_BOTH); }
inline auto sendBytes(Socket socket, const char* data, int size, int flags) {
    return send(socket, data, size, flags);
}
#else
using Socket = int;
using SocketLength = socklen_t;
inline constexpr Socket invalidSocket = -1;
inline int initialize() { return 0; }
inline void cleanup() {}
inline int lastError() { return errno; }
inline bool timedOut() {
    const int code = lastError();
    return code == EAGAIN || code == EWOULDBLOCK || code == ETIMEDOUT;
}
inline void closeSocket(Socket socket) { close(socket); }
inline void shutdownSocket(Socket socket) { shutdown(socket, SHUT_RDWR); }
inline auto sendBytes(Socket socket, const char* data, int size, int flags) {
    ssize_t sent;
    do { sent = send(socket, data, size, flags | MSG_NOSIGNAL); }
    while (sent < 0 && errno == EINTR);
    return sent;
}
#endif

inline constexpr int socketError = -1;

inline auto receiveBytes(Socket socket, char* data, int size, int flags) {
#ifdef _WIN32
    return recv(socket, data, size, flags);
#else
    ssize_t received;
    do { received = recv(socket, data, size, flags); }
    while (received < 0 && errno == EINTR);
    return received;
#endif
}

inline bool setTimeout(Socket socket, int option, int milliseconds) {
#ifdef _WIN32
    return setsockopt(socket, SOL_SOCKET, option,
                      reinterpret_cast<const char*>(&milliseconds), sizeof(milliseconds)) == 0;
#else
    const timeval timeout{milliseconds / 1000, (milliseconds % 1000) * 1000};
    return setsockopt(socket, SOL_SOCKET, option, &timeout, sizeof(timeout)) == 0;
#endif
}

} // namespace ahs::net
