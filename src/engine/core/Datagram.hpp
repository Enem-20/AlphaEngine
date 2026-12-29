#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <cstdint>
#if !ALPHA_PS1
#include <cstring>
#include <span>
#include <utility>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#endif

namespace Alpha::Engine::Net {

// IPv4 address and port in host byte order. Port zero requests an ephemeral
// port when binding. Use address zero only to listen on all interfaces.
struct Endpoint {
    std::uint32_t address{};
    std::uint16_t port{};
    static constexpr Endpoint loopback(unsigned short port) { return {0x7f000001u, port}; }
    bool operator==(const Endpoint&) const = default;
};

#if !ALPHA_PS1
class Datagram {
#if defined(_WIN32)
    using Socket = SOCKET;
    using Length = int;
    static constexpr Socket invalid = INVALID_SOCKET;
    static int error() { return WSAGetLastError(); }
    static bool waiting(int code) { return code == WSAEWOULDBLOCK; }
    static bool interrupted(int code) { return code == WSAEINTR; }
#else
    using Socket = int;
    using Length = socklen_t;
    static constexpr Socket invalid = -1;
    static int error() { return errno; }
    static bool waiting(int code) { return code == EAGAIN || code == EWOULDBLOCK; }
    static bool interrupted(int code) { return code == EINTR; }
#endif
    Socket socket_{invalid};
    static auto failure(const char* operation, int code = error()) {
        return fail(std::string("UDP ") + operation + " failed (" + std::to_string(code) + ")");
    }
    static sockaddr_in native(Endpoint endpoint) {
        sockaddr_in result{};
        result.sin_family = AF_INET;
        result.sin_addr.s_addr = htonl(endpoint.address);
        result.sin_port = htons(endpoint.port);
        return result;
    }
    static Endpoint endpoint(const sockaddr_in& addr) {
        return {ntohl(addr.sin_addr.s_addr), ntohs(addr.sin_port)};
    }

  public:
    static constexpr unsigned mtu = 1200;

    Datagram() = default;
    Datagram(const Datagram&) = delete;
    Datagram& operator=(const Datagram&) = delete;
    Datagram(Datagram&& other) noexcept : socket_(std::exchange(other.socket_, invalid)) {}
    Datagram& operator=(Datagram&& other) noexcept {
        if (this != &other) {
            close();
            socket_ = std::exchange(other.socket_, invalid);
        }
        return *this;
    }
    ~Datagram() { close(); }

    void close() noexcept {
        if (socket_ == invalid) return;
#if defined(_WIN32)
        ::closesocket(socket_);
        ::WSACleanup();
#else
        ::close(socket_);
#endif
        socket_ = invalid;
    }

    [[nodiscard]] Status open(Endpoint bindTo) {
        if (socket_ != invalid) return fail("UDP socket already open");
        Datagram pending;
#if defined(_WIN32)
        WSADATA startup{};
        if (int code = ::WSAStartup(MAKEWORD(2, 2), &startup)) return failure("startup", code);
#endif
        pending.socket_ = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (pending.socket_ == invalid) {
            const int code = error();
#if defined(_WIN32)
            ::WSACleanup();
#endif
            return failure("socket", code);
        }
#if defined(_WIN32)
        u_long enabled = 1;
        if (::ioctlsocket(pending.socket_, FIONBIO, &enabled)) return failure("nonblocking mode");
#else
        const int flags = ::fcntl(pending.socket_, F_GETFL);
        if (flags < 0 || ::fcntl(pending.socket_, F_SETFL, flags | O_NONBLOCK) < 0 ||
            ::fcntl(pending.socket_, F_SETFD, FD_CLOEXEC) < 0)
            return failure("nonblocking mode");
#endif
        auto addr = native(bindTo);
        if (::bind(pending.socket_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)))
            return failure("bind");
        *this = std::move(pending);
        return {};
    }

    [[nodiscard]] Result<Endpoint> local() const {
        if (socket_ == invalid) return fail("UDP socket closed");
        sockaddr_in addr{};
        Length length = sizeof(addr);
        if (::getsockname(socket_, reinterpret_cast<sockaddr*>(&addr), &length)) return failure("getsockname");
        return endpoint(addr);
    }

    [[nodiscard]] Status send(Endpoint to, std::span<const unsigned char> data) {
        if (socket_ == invalid) return fail("UDP socket closed");
        if (!to.port || !to.address) return fail("Invalid UDP destination");
        if (data.empty() || data.size() > mtu) return fail("Invalid UDP payload size");
        auto addr = native(to);
        for (;;) {
            auto n = ::sendto(socket_, reinterpret_cast<const char*>(data.data()), int(data.size()), 0,
                              reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
            if (n >= 0) {
                if (unsigned(n) != data.size()) return fail("Incomplete UDP send");
                return {};
            }
            auto code = error();
            if (!interrupted(code)) return failure("send", code);
        }
    }

    // One attempt consumes at most one packet. Zero means the queue is empty.
    // Discard oversized packets in full. Never publish a partial payload.
    [[nodiscard]] Result<unsigned> receive(Endpoint& from, std::span<unsigned char> buffer) {
        if (socket_ == invalid) return fail("UDP socket closed");
        if (buffer.empty()) return fail("Empty UDP receive buffer");
        unsigned char bytes[mtu + 1];
        sockaddr_in addr{};
        for (;;) {
            Length length = sizeof(addr);
            auto n = ::recvfrom(socket_, reinterpret_cast<char*>(bytes), sizeof(bytes), 0,
                                reinterpret_cast<sockaddr*>(&addr), &length);
            if (n < 0) {
                auto code = error();
                if (waiting(code)) return 0u;
                if (interrupted(code)) continue;
#if defined(_WIN32)
                if (code == WSAEMSGSIZE) return fail("Oversized UDP datagram");
#endif
                return failure("receive", code);
            }
            if (!n || unsigned(n) > mtu || unsigned(n) > buffer.size()) return fail("Invalid UDP datagram size");
            std::memcpy(buffer.data(), bytes, unsigned(n));
            from = endpoint(addr);
            return unsigned(n);
        }
    }
};
#endif
} // namespace Alpha::Engine::Net
