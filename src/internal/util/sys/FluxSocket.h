//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#if Flux_OS_WIN
#include <errno.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#define socklen_t int
#define flux_be32toh ntohl
#define GetSockError() WSAGetLastError()
#define SetSockError(e) WSASetLastError(e)
#define setsockopt(a, b, c, d, e) (setsockopt)(a, b, c, (const char*)d, (int)e)
#define FLUX_NO_SIGNAL 0
#define flux_poll WSAPoll
#else
#include <errno.h>
#include <netinet/in.h>
#if Flux_OS_APPLE
#include <TargetConditionals.h>
#include <libkern/OSByteOrder.h>
#define flux_be32toh OSSwapBigToHostInt32
#define FLUX_NO_SIGNAL SO_NOSIGPIPE
#else
#define flux_be32toh be32toh
#define FLUX_NO_SIGNAL MSG_NOSIGNAL
#endif
#define flux_poll poll
#define GetSockError() errno
#define SetSockError(e) (errno = (e))
#endif

#define flux_ntohl ntohl
#define flux_htons htons
#define flux_htonl htonl
#define flux_ntohs ntohs
#define flux_inet_addr inet_addr
#define flux_inet_pton inet_pton
#define flux_inet_ntoa inet_ntoa

namespace fluxrtc::net {

using SocketHandle = int;
inline constexpr SocketHandle kInvalidSocket = -1;

/// Trivially-copyable IPv4/IPv6 transport endpoint (address + port + protocol).
/// Safe to embed inside legacy zero-initialized C structs while exposing a clean C++20 API.
class IpAddress {
public:
    IpAddress() = default;

    void set(std::string_view ip, uint16_t port, FluxIpFamilyType family, FluxSocketProtocol protocol);
    void setAny(uint16_t port, FluxIpFamilyType family, FluxSocketProtocol protocol);
    void setIPv4(uint32_t ipv4NetOrder, uint16_t port, FluxSocketProtocol protocol);
    void setIPv4Network(uint32_t ipv4NetOrder, uint16_t portNetOrder,
                        FluxSocketProtocol protocol = Flux_Socket_Protocol_Udp);
    void setIPv6(const uint8_t ip[16], uint16_t port, FluxSocketProtocol protocol);
    void setPort(uint16_t port);

    [[nodiscard]] uint32_t ipv4() const noexcept;
    [[nodiscard]] std::string ipString() const;
    void writeIpString(char* dst, size_t dstLen) const;

    /// Returns port in host byte order.
    [[nodiscard]] uint16_t port() const noexcept;
    /// Returns port in network byte order (sin_port / sin6_port).
    [[nodiscard]] uint16_t networkPort() const noexcept;

    [[nodiscard]] FluxIpFamilyType family() const noexcept { return family_; }
    void setFamily(FluxIpFamilyType f) noexcept { family_ = f; }

    [[nodiscard]] FluxSocketProtocol protocol() const noexcept { return protocol_; }
    void setProtocol(FluxSocketProtocol p) noexcept { protocol_ = p; }

    [[nodiscard]] const struct sockaddr* rawAddr() const noexcept;
    [[nodiscard]] struct sockaddr* rawAddr() noexcept;
    [[nodiscard]] socklen_t rawLen() const noexcept;

    /// Compares endpoint IP + port (supports both IPv4 and IPv6).
    [[nodiscard]] bool equalsEndpoint(const IpAddress& other) const noexcept;
    [[nodiscard]] bool operator==(const IpAddress& other) const noexcept { return equalsEndpoint(other); }

private:
    int32_t port_{0};
    uint32_t mapAddress_{0};
    FluxIpFamilyType family_{Flux_IpFamilyType_IPV4};
    FluxSocketProtocol protocol_{Flux_Socket_Protocol_Udp};
    uint8_t address_[16]{};
    struct sockaddr_in addr4_{};
    struct sockaddr_in6 addr6_{};
};

static_assert(std::is_trivially_copyable_v<IpAddress>, "IpAddress must remain trivially copyable");

/// RAII wrapper owning a BSD/Winsock socket handle.
class Socket {
public:
    Socket() noexcept = default;
    explicit Socket(SocketHandle fd) noexcept : fd_(fd) {}
    ~Socket() { close(); }

    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    Socket(Socket&& other) noexcept : fd_(other.fd_) { other.fd_ = kInvalidSocket; }
    Socket& operator=(Socket&& other) noexcept {
        if (this != &other) {
            close();
            fd_ = other.fd_;
            other.fd_ = kInvalidSocket;
        }
        return *this;
    }

    [[nodiscard]] static Socket create(FluxIpFamilyType family, FluxSocketProtocol protocol);

    [[nodiscard]] bool isValid() const noexcept { return fd_ >= 0; }
    [[nodiscard]] explicit operator bool() const noexcept { return isValid(); }
    [[nodiscard]] SocketHandle handle() const noexcept { return fd_; }

    /// Detaches and returns the underlying handle without closing it.
    [[nodiscard]] SocketHandle release() noexcept {
        const SocketHandle out = fd_;
        fd_ = kInvalidSocket;
        return out;
    }

    int32_t setNonBlocking();
    int32_t bindAndListen(const IpAddress& addr);
    int32_t connect(const IpAddress& remote);
    [[nodiscard]] Socket accept(IpAddress& peerOut);
    int32_t send(const void* data, int32_t len);
    int32_t send(const void* data, int32_t len, int32_t flags);
    int32_t sendTo(const void* data, int32_t len, const IpAddress& remote, int32_t flags = 0);
    int32_t recv(void* buffer, int32_t len, int32_t flags = 0);
    int32_t recvFrom(void* buffer, int32_t len, IpAddress& peerOut);
    void close() noexcept;

private:
    SocketHandle fd_{kInvalidSocket};
};

// ---------------------------------------------------------------------------
// Low-level socket handle operations (for C-style session structs)
// ---------------------------------------------------------------------------
[[nodiscard]] SocketHandle createSocket(FluxIpFamilyType family, FluxSocketProtocol protocol);
int32_t setNonBlocking(SocketHandle fd);
int32_t closeSocket(SocketHandle fd);
int32_t listen(SocketHandle fd, const IpAddress& addr);
int32_t connect(SocketHandle fd, const IpAddress& remote);
int32_t accept(SocketHandle fd, IpAddress& peerOut);
int32_t send(SocketHandle fd, const void* data, int32_t len);
int32_t sendWithFlags(SocketHandle fd, const void* data, int32_t len, int32_t flags);
int32_t sendTo(SocketHandle fd, const void* data, int32_t len, const IpAddress& remote, int32_t flags);
int32_t recv(SocketHandle fd, void* buffer, int32_t len, int32_t flags);
int32_t recvFrom(SocketHandle fd, void* buffer, int32_t len, IpAddress& peerOut);

// ---------------------------------------------------------------------------
// Local interface enumeration & DNS resolution
// ---------------------------------------------------------------------------
[[nodiscard]] bool isUsableLocalIp(std::string_view ip) noexcept;
[[nodiscard]] std::vector<std::string> localIpAddresses(FluxIpFamilyType family);
[[nodiscard]] std::string primaryLocalIp(FluxIpFamilyType family);
int32_t getPrimaryLocalIp(FluxIpFamilyType family, char* dst, size_t dstLen);
[[nodiscard]] std::string resolveHost(FluxIpFamilyType family, std::string_view domain);
int32_t resolveHost(FluxIpFamilyType family, std::string_view domain, char* dst, size_t dstLen);

} // namespace fluxrtc::net
