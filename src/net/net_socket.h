#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>

#include "net_protocol.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>

#pragma comment(lib, "ws2_32.lib")

namespace turncoat::net::detail {

inline uint64_t NowUs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

inline bool EnsureWsaInit(std::string* out_error = nullptr) {
    static std::atomic<int> s_state{0}; // 0=uninit, 1=ok, -1=fail
    int cur = s_state.load(std::memory_order_acquire);
    if (cur == 1) return true;
    if (cur == -1) {
        if (out_error) *out_error = "WSAStartup previously failed";
        return false;
    }
    WSADATA wsa{};
    int res = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (res != 0) {
        s_state.store(-1, std::memory_order_release);
        if (out_error) *out_error = "WSAStartup failed with error " + std::to_string(res);
        return false;
    }
    s_state.store(1, std::memory_order_release);
    return true;
}

inline void DisableUdpConnReset(SOCKET sock) {
    DWORD bytes_returned = 0;
    BOOL new_behavior = FALSE;
    WSAIoctl(sock, SIO_UDP_CONNRESET, &new_behavior, sizeof(new_behavior),
             nullptr, 0, &bytes_returned, nullptr, nullptr);
}

class UdpSocket {
public:
    UdpSocket() = default;
    ~UdpSocket() { Close(); }
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    bool Open(uint16_t bind_port, bool enable_broadcast, bool reuse_addr, std::string* out_error = nullptr, bool loopback_only = false) {
        Close();
        if (!EnsureWsaInit(out_error)) return false;

        sock_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (sock_ == INVALID_SOCKET) {
            if (out_error) *out_error = "socket(AF_INET, SOCK_DGRAM) failed: " + std::to_string(WSAGetLastError());
            return false;
        }

        // Non-blocking mode
        u_long nonblock = 1;
        ioctlsocket(sock_, FIONBIO, &nonblock);

        // Disable Windows ICMP Port Unreachable -> WSAECONNRESET trap
        DisableUdpConnReset(sock_);

        if (reuse_addr) {
            BOOL opt = TRUE;
            setsockopt(sock_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
        }

        if (enable_broadcast) {
            BOOL opt = TRUE;
            setsockopt(sock_, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&opt), sizeof(opt));
        }

        // Large 4 MB UDP socket buffers so streaming 4,000-10,000 soldiers never drops datagrams
        int buf_bytes = 4 * 1024 * 1024;
        setsockopt(sock_, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&buf_bytes), sizeof(buf_bytes));
        setsockopt(sock_, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&buf_bytes), sizeof(buf_bytes));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = loopback_only ? htonl(INADDR_LOOPBACK) : INADDR_ANY;
        addr.sin_port = htons(bind_port);

        if (bind(sock_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
            int err = WSAGetLastError();
            if (out_error) {
                *out_error = "bind(UDP:" + std::to_string(bind_port) + ") failed: WSA " + std::to_string(err);
            }
            Close();
            return false;
        }

        sockaddr_in actual{};
        int actual_len = sizeof(actual);
        if (getsockname(sock_, reinterpret_cast<sockaddr*>(&actual), &actual_len) == 0) {
            bound_port_ = ntohs(actual.sin_port);
        } else {
            bound_port_ = bind_port;
        }
        return true;
    }

    void Close() {
        if (sock_ != INVALID_SOCKET) {
            closesocket(sock_);
            sock_ = INVALID_SOCKET;
        }
        bound_port_ = 0;
    }

    bool IsOpen() const { return sock_ != INVALID_SOCKET; }
    uint16_t BoundPort() const { return bound_port_; }

    bool SendTo(const sockaddr_in& dst, const void* data, size_t len) const {
        if (sock_ == INVALID_SOCKET || !data || len == 0 || len > kMaxPacketBytes) return false;
        int sent = sendto(sock_, reinterpret_cast<const char*>(data), static_cast<int>(len), 0,
                          reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
        if (len >= sizeof(PacketHeader) && sent == static_cast<int>(len)) sent_[static_cast<const PacketHeader*>(data)->type & 31u] += len;
        return sent == static_cast<int>(len);
    }
    // Bytes, 0 = of every PacketType
    uint64_t Sent(uint8_t type) const {
        if (type != 0u) return sent_[type & 31u];
        uint64_t sum = 0u;
        for (const uint64_t n : sent_) sum += n;
        return sum;
    }

    // Returns the bytes received, 0 for a packet that is empty or too long, < 0 when there is none
    int RecvFrom(void* buf, size_t cap, sockaddr_in& out_from) const {
        if (sock_ == INVALID_SOCKET || !buf || cap == 0) return -1;
        int from_len = sizeof(out_from);
        std::memset(&out_from, 0, sizeof(out_from));
        int r = recvfrom(sock_, reinterpret_cast<char*>(buf), static_cast<int>(cap), 0,
                         reinterpret_cast<sockaddr*>(&out_from), &from_len);
        if (r == SOCKET_ERROR) {
            int err = WSAGetLastError();
            return err == WSAECONNRESET || err == WSAEMSGSIZE ? 0 : -1;
        }
        return r;
    }

private:
    mutable std::array<uint64_t, 32> sent_{}; // bytes by PacketType
    SOCKET sock_ = INVALID_SOCKET;
    uint16_t bound_port_ = 0;
};

inline bool MakeSockAddr(const std::string& ip, uint16_t port, sockaddr_in& out_addr) {
    std::memset(&out_addr, 0, sizeof(out_addr));
    out_addr.sin_family = AF_INET;
    out_addr.sin_port = htons(port);
    if (ip == "255.255.255.255") {
        out_addr.sin_addr.s_addr = INADDR_BROADCAST;
        return true;
    }
    if (ip == "localhost") {
        out_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        return true;
    }
    if (inet_pton(AF_INET, ip.c_str(), &out_addr.sin_addr) == 1) {
        return true;
    }
    // Fallback DNS resolution if hostname given
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(ip.c_str(), nullptr, &hints, &res) == 0 && res != nullptr) {
        out_addr.sin_addr = reinterpret_cast<const sockaddr_in*>(res->ai_addr)->sin_addr;
        freeaddrinfo(res);
        return true;
    }
    return false;
}

inline std::string SockAddrIp(const sockaddr_in& addr) {
    char buf[INET_ADDRSTRLEN]{};
    inet_ntop(AF_INET, &addr.sin_addr, buf, sizeof(buf));
    return std::string(buf);
}

inline bool SockAddrEqual(const sockaddr_in& a, const sockaddr_in& b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

template <typename PayloadT>
inline bool SendTypedPacket(
    const UdpSocket& sock,
    const sockaddr_in& dst,
    PacketType type,
    uint16_t client_id,
    const PayloadT& payload,
    uint8_t flags = 0)
{
    static_assert(sizeof(PacketHeader) + sizeof(PayloadT) <= kMaxPacketBytes, "Typed packet exceeds MTU");
    uint8_t buf[sizeof(PacketHeader) + sizeof(PayloadT)];
    PacketHeader hdr{};
    hdr.magic = kProtocolMagic;
    hdr.version = kProtocolVersion;
    hdr.type = static_cast<uint8_t>(type);
    hdr.flags = flags;
    hdr.client_id = client_id;
    hdr.payload_size = static_cast<uint16_t>(sizeof(PayloadT));
    std::memcpy(buf, &hdr, sizeof(hdr));
    std::memcpy(buf + sizeof(hdr), &payload, sizeof(payload));
    return sock.SendTo(dst, buf, sizeof(buf));
}

} // namespace turncoat::net::detail
