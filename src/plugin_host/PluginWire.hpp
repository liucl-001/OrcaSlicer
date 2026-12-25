// Plugin wire format: length-prefixed JSON frames over a loopback TCP connection.
//
// Frame = 4-byte big-endian payload length + UTF-8 JSON payload. The transport is deliberately
// dumb here; a WebSocket upgrade can be layered on top later without touching the supervisor,
// because everything above this file only sees "send this JSON, receive that JSON".
//
// All sockets are blocking; callers that need timeouts wrap the calls (see select_readable).

#pragma once

#include <cstdint>
#include <cstring>
#include <string>

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX // std::min/std::max must survive windows.h
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <windows.h>
using ph_socket = SOCKET;
static constexpr ph_socket ph_invalid_socket = INVALID_SOCKET;
#else
#  include <arpa/inet.h>
#  include <netinet/in.h>
#  include <netinet/tcp.h>
#  include <sys/select.h>
#  include <sys/socket.h>
#  include <unistd.h>
using ph_socket = int;
static constexpr ph_socket ph_invalid_socket = -1;
#endif

namespace ph {

// Frame size ceiling. A plugin that claims a larger frame is rejected rather than trusted;
// big payloads belong on the blob channel, not on the control connection.
constexpr size_t kMaxFrameBytes = 8u << 20;

inline int last_socket_error()
{
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

inline void close_socket(ph_socket s)
{
    if (s == ph_invalid_socket)
        return;
#ifdef _WIN32
    closesocket(s);
#else
    ::close(s);
#endif
}

inline bool send_all(ph_socket s, const char* data, size_t size)
{
    while (size > 0) {
#ifdef _WIN32
        const int n = ::send(s, data, static_cast<int>(size), 0);
#else
        const ssize_t n = ::send(s, data, size, 0);
#endif
        if (n <= 0)
            return false;
        data += n;
        size -= static_cast<size_t>(n);
    }
    return true;
}

inline bool recv_exact(ph_socket s, char* data, size_t size)
{
    while (size > 0) {
#ifdef _WIN32
        const int n = ::recv(s, data, static_cast<int>(size), 0);
#else
        const ssize_t n = ::recv(s, data, size, 0);
#endif
        if (n <= 0)
            return false;
        data += n;
        size -= static_cast<size_t>(n);
    }
    return true;
}

// Returns false when the peer is gone or the frame is unusable. A frame longer than `max_bytes`
// is treated as a protocol violation; `oversized` distinguishes that case from a dead connection so
// the caller can count it as a plugin defect rather than a transport failure.
inline bool recv_frame(ph_socket s, std::string& out, size_t max_bytes = kMaxFrameBytes,
                       bool* oversized = nullptr)
{
    if (oversized != nullptr)
        *oversized = false;

    unsigned char header[4];
    if (!recv_exact(s, reinterpret_cast<char*>(header), sizeof(header)))
        return false;

    const uint32_t size = (uint32_t(header[0]) << 24) | (uint32_t(header[1]) << 16) |
                          (uint32_t(header[2]) << 8) | uint32_t(header[3]);
    if (size > max_bytes) {
        if (oversized != nullptr)
            *oversized = true;
        return false;
    }

    out.resize(size);
    if (size == 0)
        return true;
    return recv_exact(s, out.data(), size);
}

inline bool send_frame(ph_socket s, const std::string& payload)
{
    if (payload.size() > kMaxFrameBytes)
        return false;
    unsigned char header[4];
    const uint32_t size = static_cast<uint32_t>(payload.size());
    header[0] = static_cast<unsigned char>((size >> 24) & 0xFF);
    header[1] = static_cast<unsigned char>((size >> 16) & 0xFF);
    header[2] = static_cast<unsigned char>((size >> 8) & 0xFF);
    header[3] = static_cast<unsigned char>(size & 0xFF);
    return send_all(s, reinterpret_cast<const char*>(header), sizeof(header)) &&
           (payload.empty() || send_all(s, payload.data(), payload.size()));
}

// Waits until the socket has data or `timeout_ms` elapses.
inline bool select_readable(ph_socket s, int timeout_ms)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    timeval tv;
    tv.tv_sec  = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
#ifdef _WIN32
    return ::select(0, &set, nullptr, nullptr, &tv) > 0;
#else
    return ::select(s + 1, &set, nullptr, nullptr, &tv) > 0;
#endif
}

inline void configure_socket(ph_socket s)
{
    const int one = 1;
    ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
}

// Creates a listening socket bound to 127.0.0.1 on an ephemeral port; returns the port via
// `out_port`. Returns ph_invalid_socket on failure.
inline ph_socket listen_loopback(uint16_t& out_port)
{
#ifdef _WIN32
    static bool wsa_ready = false;
    if (!wsa_ready) {
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
            return ph_invalid_socket;
        wsa_ready = true;
    }
#endif
    ph_socket s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == ph_invalid_socket)
        return ph_invalid_socket;

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port        = 0;
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        ::listen(s, 1) != 0) {
        close_socket(s);
        return ph_invalid_socket;
    }

    sockaddr_in bound{};
#ifdef _WIN32
    int len = sizeof(bound);
#else
    socklen_t len = sizeof(bound);
#endif
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&bound), &len) != 0) {
        close_socket(s);
        return ph_invalid_socket;
    }
    out_port = ntohs(bound.sin_port);
    return s;
}

// Accepts one connection, honouring a deadline. `timeout_ms < 0` waits forever.
inline ph_socket accept_with_timeout(ph_socket listener, int timeout_ms)
{
    if (timeout_ms >= 0 && !select_readable(listener, timeout_ms))
        return ph_invalid_socket;
    ph_socket s = ::accept(listener, nullptr, nullptr);
    if (s != ph_invalid_socket)
        configure_socket(s);
    return s;
}

// Connects to 127.0.0.1:port. Used by the plugin-side runtime and the chaos plugin.
inline ph_socket connect_loopback(uint16_t port, int timeout_ms = 5000)
{
#ifdef _WIN32
    static bool wsa_ready = false;
    if (!wsa_ready) {
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
            return ph_invalid_socket;
        wsa_ready = true;
    }
#endif
    ph_socket s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == ph_invalid_socket)
        return ph_invalid_socket;

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port        = htons(port);

    // The listener is already up by the time the child starts, so a short retry loop is enough;
    // the timeout guards against a firewall silently dropping the SYN.
    for (int waited = 0; waited <= timeout_ms; waited += 20) {
        if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
            configure_socket(s);
            return s;
        }
#ifdef _WIN32
        Sleep(20);
#else
        usleep(20 * 1000);
#endif
    }
    close_socket(s);
    return ph_invalid_socket;
}

inline void shutdown_socket(ph_socket s)
{
    if (s == ph_invalid_socket)
        return;
#ifdef _WIN32
    ::shutdown(s, SD_BOTH);
#else
    ::shutdown(s, SHUT_RDWR);
#endif
}

} // namespace ph
