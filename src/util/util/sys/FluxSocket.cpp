//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/sys/FluxSocket.h>
#include <internal/util/sys/FluxLog.h>

#if Flux_OS_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#endif

#include <cstring>
#include <fcntl.h>

namespace fluxrtc::net {

namespace {

inline auto& ipv4AddrField(struct sockaddr_in& addr4) noexcept {
#if Flux_OS_WIN
    return addr4.sin_addr.S_un.S_addr;
#else
    return addr4.sin_addr.s_addr;
#endif
}

inline uint32_t ipv4AddrField(const struct sockaddr_in& addr4) noexcept {
#if Flux_OS_WIN
    return static_cast<uint32_t>(addr4.sin_addr.S_un.S_addr);
#else
    return static_cast<uint32_t>(addr4.sin_addr.s_addr);
#endif
}

} // namespace

// ---------------------------------------------------------------------------
// IpAddress
// ---------------------------------------------------------------------------

void IpAddress::set(std::string_view ip, uint16_t port, FluxIpFamilyType family, FluxSocketProtocol protocol) {
    port_ = port;
    family_ = family;
    protocol_ = protocol;

    std::memset(address_, 0, sizeof(address_));
    const size_t copyLen = ip.size() < sizeof(address_) ? ip.size() : sizeof(address_);
    if (copyLen > 0) {
        std::memcpy(address_, ip.data(), copyLen);
    }

    const std::string ipStr(ip);
    if (family == Flux_IpFamilyType_IPV4) {
        addr4_.sin_family = AF_INET;
        addr4_.sin_port = htons(port);
        ipv4AddrField(addr4_) = inet_addr(ipStr.c_str());
    } else {
        addr6_.sin6_family = AF_INET6;
        addr6_.sin6_port = htons(port);
        inet_pton(AF_INET6, ipStr.c_str(), &addr6_.sin6_addr);
    }
}

void IpAddress::setAny(uint16_t port, FluxIpFamilyType family, FluxSocketProtocol protocol) {
    if (family == Flux_IpFamilyType_IPV6) {
        uint8_t zero[16] = {};
        setIPv6(zero, port, protocol);
    } else {
        setIPv4(0, port, protocol);
    }
}

void IpAddress::setIPv4(uint32_t ipv4NetOrder, uint16_t port, FluxSocketProtocol protocol) {
    port_ = port;
    family_ = Flux_IpFamilyType_IPV4;
    protocol_ = protocol;
    addr4_.sin_family = AF_INET;
    addr4_.sin_port = htons(port);
    ipv4AddrField(addr4_) = ipv4NetOrder;
}

void IpAddress::setIPv4Network(uint32_t ipv4NetOrder, uint16_t portNetOrder, FluxSocketProtocol protocol) {
    port_ = ntohs(portNetOrder);
    family_ = Flux_IpFamilyType_IPV4;
    protocol_ = protocol;
    addr4_.sin_family = AF_INET;
    addr4_.sin_port = portNetOrder;
    ipv4AddrField(addr4_) = ipv4NetOrder;
}

void IpAddress::setIPv6(const uint8_t ip[16], uint16_t port, FluxSocketProtocol protocol) {
    port_ = port;
    family_ = Flux_IpFamilyType_IPV6;
    protocol_ = protocol;
    addr6_.sin6_family = AF_INET6;
    addr6_.sin6_port = htons(port);
    if (ip != nullptr) {
        std::memcpy(&addr6_.sin6_addr, ip, 16);
    } else {
        std::memset(&addr6_.sin6_addr, 0, 16);
    }
}

void IpAddress::setPort(uint16_t port) {
    port_ = port;
    if (family_ == Flux_IpFamilyType_IPV6) {
        addr6_.sin6_port = htons(port);
    } else {
        addr4_.sin_port = htons(port);
    }
}

uint32_t IpAddress::ipv4() const noexcept {
    return ipv4AddrField(addr4_);
}

std::string IpAddress::ipString() const {
    char buf[INET6_ADDRSTRLEN] = {};
    writeIpString(buf, sizeof(buf));
    return std::string(buf);
}

void IpAddress::writeIpString(char* dst, size_t dstLen) const {
    if (dst == nullptr || dstLen == 0) {
        return;
    }
    dst[0] = '\0';
    if (family_ == Flux_IpFamilyType_IPV4) {
        inet_ntop(AF_INET, &addr4_.sin_addr, dst, static_cast<socklen_t>(dstLen));
    } else {
        inet_ntop(AF_INET6, &addr6_.sin6_addr, dst, static_cast<socklen_t>(dstLen));
    }
}

uint16_t IpAddress::port() const noexcept {
    return ntohs(networkPort());
}

uint16_t IpAddress::networkPort() const noexcept {
    return family_ == Flux_IpFamilyType_IPV4 ? addr4_.sin_port : addr6_.sin6_port;
}

const struct sockaddr* IpAddress::rawAddr() const noexcept {
    return family_ == Flux_IpFamilyType_IPV4
               ? reinterpret_cast<const struct sockaddr*>(&addr4_)
               : reinterpret_cast<const struct sockaddr*>(&addr6_);
}

struct sockaddr* IpAddress::rawAddr() noexcept {
    return family_ == Flux_IpFamilyType_IPV4
               ? reinterpret_cast<struct sockaddr*>(&addr4_)
               : reinterpret_cast<struct sockaddr*>(&addr6_);
}

socklen_t IpAddress::rawLen() const noexcept {
    return family_ == Flux_IpFamilyType_IPV4
               ? static_cast<socklen_t>(sizeof(struct sockaddr_in))
               : static_cast<socklen_t>(sizeof(struct sockaddr_in6));
}

bool IpAddress::equalsEndpoint(const IpAddress& other) const noexcept {
    if (family_ != other.family_) {
        return false;
    }
    if (family_ == Flux_IpFamilyType_IPV4) {
        return ipv4AddrField(addr4_) == ipv4AddrField(other.addr4_) &&
               addr4_.sin_port == other.addr4_.sin_port;
    }
    return std::memcmp(&addr6_.sin6_addr, &other.addr6_.sin6_addr, sizeof(addr6_.sin6_addr)) == 0 &&
           addr6_.sin6_port == other.addr6_.sin6_port;
}

// ---------------------------------------------------------------------------
// Low-level socket handle operations
// ---------------------------------------------------------------------------

SocketHandle createSocket(FluxIpFamilyType family, FluxSocketProtocol protocol) {
    constexpr int32_t kRecvTimeoutMs = 800;
    const int32_t on = 1;

#if Flux_OS_WIN
    WSADATA wsaData{};
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif

    const int domain = (family == Flux_IpFamilyType_IPV4) ? AF_INET : AF_INET6;
    const int type = (protocol == Flux_Socket_Protocol_Tcp) ? SOCK_STREAM : SOCK_DGRAM;
    const SocketHandle fd = ::socket(domain, type, 0);
    if (fd == kInvalidSocket) {
        log::error("create socket error: %d", GetSockError());
        return fd;
    }

#if Flux_OS_WIN
    const int32_t timeout = kRecvTimeoutMs;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
#else
    struct timeval tv{};
    tv.tv_sec = 0;
    tv.tv_usec = kRecvTimeoutMs * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    const int value = 1;
    setsockopt(fd, SOL_SOCKET, FLUX_NO_SIGNAL, &value, sizeof(value));
#endif

    if (protocol == Flux_Socket_Protocol_Tcp) {
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
    }

    return fd;
}

int32_t setNonBlocking(SocketHandle fd) {
#if Flux_OS_WIN
    if (fd != static_cast<SocketHandle>(INVALID_SOCKET)) {
        u_long mode = 1;
        ioctlsocket(fd, FIONBIO, &mode);
    }
#else
    if (fd >= 0) {
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    }
#endif
    return Flux_Ok;
}

int32_t closeSocket(SocketHandle fd) {
    if (fd == kInvalidSocket) {
        return Flux_Ok;
    }
#if Flux_OS_WIN
    closesocket(fd);
#else
    ::close(fd);
#endif
    return Flux_Ok;
}

int32_t listen(SocketHandle fd, const IpAddress& addr) {
    const int32_t err = ::bind(fd, addr.rawAddr(), addr.rawLen());
    if (err != Flux_Ok) {
        return log::errorCode(err, "socket bind error");
    }
    if (addr.protocol() == Flux_Socket_Protocol_Tcp) {
        return ::listen(fd, 5);
    }
    return Flux_Ok;
}

int32_t connect(SocketHandle fd, const IpAddress& remote) {
    return ::connect(fd, remote.rawAddr(), remote.rawLen());
}

int32_t accept(SocketHandle fd, IpAddress& peerOut) {
    socklen_t addrLen = peerOut.rawLen();
    return ::accept(fd, peerOut.rawAddr(), &addrLen);
}

int32_t send(SocketHandle fd, const void* data, int32_t len) {
    return static_cast<int32_t>(::send(fd, static_cast<const char*>(data), len, FLUX_NO_SIGNAL));
}

int32_t sendWithFlags(SocketHandle fd, const void* data, int32_t len, int32_t flags) {
    return static_cast<int32_t>(::send(fd, static_cast<const char*>(data), len, flags));
}

int32_t sendTo(SocketHandle fd, const void* data, int32_t len, const IpAddress& remote, int32_t flags) {
    return static_cast<int32_t>(
        ::sendto(fd, static_cast<const char*>(data), len, flags, remote.rawAddr(), remote.rawLen()));
}

int32_t recv(SocketHandle fd, void* buffer, int32_t len, int32_t flags) {
    return static_cast<int32_t>(::recv(fd, static_cast<char*>(buffer), len, flags));
}

int32_t recvFrom(SocketHandle fd, void* buffer, int32_t len, IpAddress& peerOut) {
    socklen_t srcLen = peerOut.rawLen();
    return static_cast<int32_t>(
        ::recvfrom(fd, static_cast<char*>(buffer), len, 0, peerOut.rawAddr(), &srcLen));
}

// ---------------------------------------------------------------------------
// RAII Socket wrapper
// ---------------------------------------------------------------------------

Socket Socket::create(FluxIpFamilyType family, FluxSocketProtocol protocol) {
    return Socket(createSocket(family, protocol));
}

int32_t Socket::setNonBlocking() { return net::setNonBlocking(fd_); }
int32_t Socket::bindAndListen(const IpAddress& addr) { return net::listen(fd_, addr); }
int32_t Socket::connect(const IpAddress& remote) { return net::connect(fd_, remote); }
Socket Socket::accept(IpAddress& peerOut) { return Socket(net::accept(fd_, peerOut)); }
int32_t Socket::send(const void* data, int32_t len) { return net::send(fd_, data, len); }
int32_t Socket::send(const void* data, int32_t len, int32_t flags) { return net::sendWithFlags(fd_, data, len, flags); }
int32_t Socket::sendTo(const void* data, int32_t len, const IpAddress& remote, int32_t flags) {
    return net::sendTo(fd_, data, len, remote, flags);
}
int32_t Socket::recv(void* buffer, int32_t len, int32_t flags) { return net::recv(fd_, buffer, len, flags); }
int32_t Socket::recvFrom(void* buffer, int32_t len, IpAddress& peerOut) { return net::recvFrom(fd_, buffer, len, peerOut); }

void Socket::close() noexcept {
    if (fd_ != kInvalidSocket) {
        closeSocket(fd_);
        fd_ = kInvalidSocket;
    }
}

} // namespace fluxrtc::net
