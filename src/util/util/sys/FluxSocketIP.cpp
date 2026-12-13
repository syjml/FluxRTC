//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/sys/FluxSocket.h>
#include <internal/util/sys/FluxLog.h>

#if Flux_OS_WIN
#include <Iphlpapi.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Iphlpapi")
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#endif

#include <cstring>
#include <vector>

namespace fluxrtc::net {

namespace {

void copyToBuffer(std::string_view src, char* dst, size_t dstLen) noexcept {
    if (dst == nullptr || dstLen == 0) {
        return;
    }
    const size_t n = src.size() < dstLen - 1 ? src.size() : dstLen - 1;
    if (n > 0) {
        std::memcpy(dst, src.data(), n);
    }
    dst[n] = '\0';
}

} // namespace

bool isUsableLocalIp(std::string_view ip) noexcept {
    if (ip.empty()) {
        return false;
    }
    if (ip.starts_with("127.0.0") || ip.starts_with("169.") || ip.starts_with("192.168.56.")) {
        return false;
    }
    return true;
}

std::string resolveHost(FluxIpFamilyType family, std::string_view domain) {
    const std::string host(domain);
    struct addrinfo* info = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, nullptr, &info) != 0 || info == nullptr) {
        return host;
    }

    std::string resolved;
    char ipBuf[INET6_ADDRSTRLEN] = {};
    for (struct addrinfo* cur = info; cur != nullptr; cur = cur->ai_next) {
        if (cur->ai_family == AF_INET && family == Flux_IpFamilyType_IPV4) {
            const auto* in4 = reinterpret_cast<const struct sockaddr_in*>(cur->ai_addr);
            if (inet_ntop(AF_INET, &in4->sin_addr, ipBuf, INET_ADDRSTRLEN) != nullptr) {
                resolved = ipBuf;
            }
            break;
        }
        if (cur->ai_family == AF_INET6 && family == Flux_IpFamilyType_IPV6) {
            const auto* in6 = reinterpret_cast<const struct sockaddr_in6*>(cur->ai_addr);
            if (inet_ntop(AF_INET6, &in6->sin6_addr, ipBuf, INET6_ADDRSTRLEN) != nullptr) {
                resolved = ipBuf;
            }
            break;
        }
    }

    freeaddrinfo(info);
    return resolved.empty() ? host : resolved;
}

int32_t resolveHost(FluxIpFamilyType family, std::string_view domain, char* dst, size_t dstLen) {
    const std::string resolved = resolveHost(family, domain);
    copyToBuffer(resolved, dst, dstLen);
    return Flux_Ok;
}

std::vector<std::string> localIpAddresses(FluxIpFamilyType family) {
    std::vector<std::string> result;
    char ipBuf[INET6_ADDRSTRLEN] = {};

#if Flux_OS_WIN
    ULONG outBufLen = 0;
    GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX, nullptr, nullptr, &outBufLen);
    if (outBufLen == 0) {
        return result;
    }
    std::vector<uint8_t> storage(outBufLen, 0);
    auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
    if (GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX, nullptr, adapters, &outBufLen) != NO_ERROR) {
        return result;
    }

    for (auto* adapter = adapters; adapter != nullptr; adapter = adapter->Next) {
        for (auto* unicast = adapter->FirstUnicastAddress; unicast != nullptr; unicast = unicast->Next) {
            const auto* sa = unicast->Address.lpSockaddr;
            if (sa == nullptr) {
                continue;
            }
            if (sa->sa_family == AF_INET && family == Flux_IpFamilyType_IPV4) {
                const auto* in4 = reinterpret_cast<const struct sockaddr_in*>(sa);
                if (inet_ntop(AF_INET, &in4->sin_addr, ipBuf, INET_ADDRSTRLEN) != nullptr) {
                    result.emplace_back(ipBuf);
                }
            } else if (sa->sa_family == AF_INET6 && family == Flux_IpFamilyType_IPV6) {
                const auto* in6 = reinterpret_cast<const struct sockaddr_in6*>(sa);
                if (IN6_IS_ADDR_UNSPECIFIED(&in6->sin6_addr) || IN6_IS_ADDR_LINKLOCAL(&in6->sin6_addr) ||
                    IN6_IS_ADDR_SITELOCAL(&in6->sin6_addr)) {
                    continue;
                }
                if (inet_ntop(AF_INET6, &in6->sin6_addr, ipBuf, INET6_ADDRSTRLEN) != nullptr) {
                    result.emplace_back(ipBuf);
                }
            }
        }
    }
#else
    struct ifaddrs* head = nullptr;
    if (getifaddrs(&head) != 0 || head == nullptr) {
        return result;
    }

    for (struct ifaddrs* cur = head; cur != nullptr; cur = cur->ifa_next) {
        if (cur->ifa_addr == nullptr) {
            continue;
        }
        if ((cur->ifa_flags & IFF_LOOPBACK) != 0 || (cur->ifa_flags & IFF_RUNNING) == 0) {
            continue;
        }
        if (cur->ifa_addr->sa_family == AF_INET && family == Flux_IpFamilyType_IPV4) {
            const auto* in4 = reinterpret_cast<const struct sockaddr_in*>(cur->ifa_addr);
            if (inet_ntop(AF_INET, &in4->sin_addr, ipBuf, INET_ADDRSTRLEN) != nullptr) {
                result.emplace_back(ipBuf);
            }
        } else if (cur->ifa_addr->sa_family == AF_INET6 && family == Flux_IpFamilyType_IPV6) {
            const auto* in6 = reinterpret_cast<const struct sockaddr_in6*>(cur->ifa_addr);
            if (inet_ntop(AF_INET6, &in6->sin6_addr, ipBuf, INET6_ADDRSTRLEN) != nullptr) {
                result.emplace_back(ipBuf);
            }
        }
    }

    freeifaddrs(head);
#endif

    return result;
}

std::string primaryLocalIp(FluxIpFamilyType family) {
    const auto ips = localIpAddresses(family);
    for (const auto& ip : ips) {
        if (family == Flux_IpFamilyType_IPV6 || isUsableLocalIp(ip)) {
            return ip;
        }
    }
    return {};
}

int32_t getPrimaryLocalIp(FluxIpFamilyType family, char* dst, size_t dstLen) {
    const std::string ip = primaryLocalIp(family);
    if (ip.empty()) {
        return ERROR_SOCKET;
    }
    copyToBuffer(ip, dst, dstLen);
    return Flux_Ok;
}

} // namespace fluxrtc::net
