/*
 * HybrisDroid IDnsResolver + /dev/socket/dnsproxyd Bridge (Chapter 6)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Serves both:
 *  - Android AIDL "dnsresolver" (returns 192.168.241.1 / 1.1.1.1 / 8.8.8.8)
 *  - Android bionic /dev/socket/dnsproxyd Unix stream socket (getaddrinfo)
 *    by forwarding IPv4 A-record queries directly over UDP:53 to the Sailfish
 *    host dnsmasq at 192.168.241.1:53 (zero recursion into bionic).
 */

#define LOG_TAG "hybrisdroid-dnsresolver"

#include <arpa/inet.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include <android/net/BnDnsResolver.h>
#include <binder/IServiceManager.h>
#include <binder/IPCThreadState.h>
#include <binder/ProcessState.h>
#include <log/log.h>

namespace {

constexpr const char* kDnsProxySocket = "/dev/socket/dnsproxyd";
constexpr const char* kHostDnsIp = "192.168.241.1";
constexpr uint16_t kHostDnsPort = 53;
constexpr int32_t kResponseQueryResult = 222;
constexpr int32_t kResponseOpFailed = 401;

bool writeAll(int fd, const void* buf, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(buf);
    while (len > 0) {
        ssize_t n = ::send(fd, p, len, MSG_NOSIGNAL);
        if (n <= 0) return false;
        p += n;
        len -= static_cast<size_t>(n);
    }
    return true;
}

bool sendBE32(int fd, uint32_t v) {
    uint32_t be = htonl(v);
    return writeAll(fd, &be, sizeof(be));
}

bool sendLenAndData(int fd, uint32_t len, const void* data) {
    if (!sendBE32(fd, len)) return false;
    if (len == 0) return true;
    return writeAll(fd, data, len);
}

bool sendCode(int fd, int code) {
    char buf[16];
    int n = snprintf(buf, sizeof(buf), "%d", code);
    if (n <= 0) return false;
    return writeAll(fd, buf, static_cast<size_t>(n) + 1);
}

// Minimal UDP:53 IPv4 A-record resolver (no bionic recursion).
std::vector<uint32_t> resolveIpv4Udp(const std::string& host) {
    std::vector<uint32_t> out;
    if (host.empty() || host.size() > 253) return out;

    // Fast path for numeric IPv4 literal
    struct in_addr lit{};
    if (::inet_pton(AF_INET, host.c_str(), &lit) == 1) {
        out.push_back(lit.s_addr);
        return out;
    }

    uint8_t pkt[512];
    memset(pkt, 0, sizeof(pkt));
    static std::atomic<uint16_t> sTxId{1};
    uint16_t tx = sTxId++;
    pkt[0] = (tx >> 8) & 0xFF;
    pkt[1] = tx & 0xFF;
    pkt[2] = 0x01;  // RD=1
    pkt[5] = 0x01;  // QDCOUNT=1

    size_t pos = 12;
    size_t start = 0;
    while (start <= host.size()) {
        size_t dot = host.find('.', start);
        size_t end = (dot == std::string::npos) ? host.size() : dot;
        size_t label_len = end - start;
        if (label_len == 0 && dot == std::string::npos) break;
        if (label_len == 0 || label_len > 63 || pos + label_len + 6 >= sizeof(pkt)) return out;
        pkt[pos++] = static_cast<uint8_t>(label_len);
        memcpy(pkt + pos, host.data() + start, label_len);
        pos += label_len;
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    pkt[pos++] = 0;     // root label
    pkt[pos++] = 0;     // QTYPE = A (1)
    pkt[pos++] = 1;
    pkt[pos++] = 0;     // QCLASS = IN (1)
    pkt[pos++] = 1;

    int sock = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sock < 0) return out;
    struct timeval tv{2, 0};
    ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(kHostDnsPort);
    ::inet_pton(AF_INET, kHostDnsIp, &dst.sin_addr);

    if (::sendto(sock, pkt, pos, 0, reinterpret_cast<struct sockaddr*>(&dst), sizeof(dst)) < 0) {
        ::close(sock);
        return out;
    }

    uint8_t resp[1500];
    ssize_t rlen = ::recv(sock, resp, sizeof(resp), 0);
    ::close(sock);
    if (rlen < 12) return out;

    uint16_t ancount = (static_cast<uint16_t>(resp[6]) << 8) | resp[7];
    size_t rpos = pos;  // skip echoed question section
    for (uint16_t i = 0; i < ancount && rpos + 12 <= static_cast<size_t>(rlen); ++i) {
        // Skip compressed or uncompressed NAME
        if ((resp[rpos] & 0xC0) == 0xC0) {
            rpos += 2;
        } else {
            while (rpos < static_cast<size_t>(rlen) && resp[rpos] != 0) {
                rpos += 1 + resp[rpos];
            }
            rpos += 1;
        }
        if (rpos + 10 > static_cast<size_t>(rlen)) break;
        uint16_t rtype = (static_cast<uint16_t>(resp[rpos]) << 8) | resp[rpos + 1];
        uint16_t rdlen = (static_cast<uint16_t>(resp[rpos + 8]) << 8) | resp[rpos + 9];
        rpos += 10;
        if (rpos + rdlen > static_cast<size_t>(rlen)) break;
        if (rtype == 1 && rdlen == 4) {
            uint32_t addr = 0;
            memcpy(&addr, resp + rpos, 4);
            out.push_back(addr);
        }
        rpos += rdlen;
    }
    return out;
}

void handleDnsClient(int cfd) {
    char buf[2048];
    ssize_t n = ::recv(cfd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) {
        ::close(cfd);
        return;
    }
    buf[n] = '\0';

    // Tokenize space-separated request ending in '\0'
    std::vector<std::string> args;
    size_t i = 0;
    while (i < static_cast<size_t>(n) && buf[i] != '\0') {
        while (i < static_cast<size_t>(n) && buf[i] == ' ') ++i;
        size_t s = i;
        while (i < static_cast<size_t>(n) && buf[i] != ' ' && buf[i] != '\0') ++i;
        if (i > s) args.emplace_back(buf + s, i - s);
    }

    if (args.empty() || args[0] != "getaddrinfo" || args.size() < 2) {
        int32_t err = 7;  // EAI_NODATA
        sendCode(cfd, kResponseOpFailed);
        sendLenAndData(cfd, sizeof(err), &err);
        ::close(cfd);
        return;
    }

    std::string host = (args[1] == "^") ? "" : args[1];
    std::string service = (args.size() >= 3 && args[2] != "^") ? args[2] : "";
    uint16_t port = service.empty() ? 0 : static_cast<uint16_t>(std::atoi(service.c_str()));
    int family = (args.size() >= 5) ? std::atoi(args[4].c_str()) : 0;
    int socktype = (args.size() >= 6) ? std::atoi(args[5].c_str()) : 0;
    int proto = (args.size() >= 7) ? std::atoi(args[6].c_str()) : 0;

    // Container bridge is IPv4-only; fail pure AF_INET6 requests immediately so
    // Chromium/curl never stall waiting on unreachable IPv6 connections.
    if (family == AF_INET6) {
        int32_t err = 7;  // EAI_NODATA
        sendCode(cfd, kResponseOpFailed);
        sendLenAndData(cfd, sizeof(err), &err);
        ::close(cfd);
        return;
    }

    auto addrs = resolveIpv4Udp(host);
    if (addrs.empty()) {
        int32_t err = 7;  // EAI_NODATA
        sendCode(cfd, kResponseOpFailed);
        sendLenAndData(cfd, sizeof(err), &err);
        ::close(cfd);
        return;
    }

    sendCode(cfd, kResponseQueryResult);
    for (uint32_t ip : addrs) {
        struct sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_port = htons(port);
        sa.sin_addr.s_addr = ip;

        sendBE32(cfd, 1);                                  // has next addrinfo
        sendBE32(cfd, 0);                                  // ai_flags
        sendBE32(cfd, AF_INET);                            // ai_family
        sendBE32(cfd, socktype ? socktype : SOCK_STREAM);  // ai_socktype
        sendBE32(cfd, proto ? proto : IPPROTO_TCP);        // ai_protocol
        sendLenAndData(cfd, sizeof(sa), &sa);              // ai_addrlen + ai_addr
        sendLenAndData(cfd, 0, nullptr);                   // ai_canonname
    }
    sendBE32(cfd, 0);  // terminator
    ::close(cfd);
}

void runDnsProxyServer() {
    ::unlink(kDnsProxySocket);
    int srv = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (srv < 0) {
        ALOGE("dnsproxyd socket() failed: %s", strerror(errno));
        return;
    }
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, kDnsProxySocket, sizeof(addr.sun_path) - 1);
    if (::bind(srv, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        ALOGE("dnsproxyd bind(%s) failed: %s", kDnsProxySocket, strerror(errno));
        ::close(srv);
        return;
    }
    ::chmod(kDnsProxySocket, 0666);
    ::listen(srv, 16);
    ALOGI("dnsproxyd listening on %s -> %s:%u", kDnsProxySocket, kHostDnsIp, kHostDnsPort);

    while (true) {
        int cfd = ::accept(srv, nullptr, nullptr);
        if (cfd < 0) continue;
        std::thread(handleDnsClient, cfd).detach();
    }
}

class HybrisDroidDnsResolver final : public ::android::net::BnDnsResolver {
   public:
    ::android::binder::Status isAlive(bool* _aidl_return) override { *_aidl_return = true; return ::android::binder::Status::ok(); }
    ::android::binder::Status registerEventListener(const ::android::sp<::android::net::metrics::INetdEventListener>& listener) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setResolverConfiguration(const ::android::net::ResolverParamsParcel& resolverParams) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status getResolverInfo(int32_t netId, ::std::vector<::std::string>* servers, ::std::vector<::std::string>* domains, ::std::vector<::std::string>* tlsServers, ::std::vector<int32_t>* params, ::std::vector<int32_t>* stats, ::std::vector<int32_t>* wait_for_pending_req_timeout_count) override {
        if (servers) *servers = {kHostDnsIp, "1.1.1.1", "8.8.8.8"};
        if (domains) *domains = {};
        if (tlsServers) *tlsServers = {};
        if (params) *params = {5000, 2, 16, 16, 8, 64};
        if (stats) *stats = {};
        if (wait_for_pending_req_timeout_count) *wait_for_pending_req_timeout_count = {0};
        return ::android::binder::Status::ok();
    }
    ::android::binder::Status startPrefix64Discovery(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status stopPrefix64Discovery(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status getPrefix64(int32_t netId, ::std::string* _aidl_return) override { *_aidl_return = ""; return ::android::binder::Status::ok(); }
    ::android::binder::Status createNetworkCache(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status destroyNetworkCache(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setLogSeverity(int32_t logSeverity) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status flushNetworkCache(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setPrefix64(int32_t netId, const ::std::string& prefix) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status registerUnsolicitedEventListener(const ::android::sp<::android::net::resolv::aidl::IDnsResolverUnsolicitedEventListener>& listener) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setResolverOptions(int32_t netId, const ::android::net::ResolverOptionsParcel& optionParams) override { return ::android::binder::Status::ok(); }
};

}  // namespace

int main() {
    std::thread(runDnsProxyServer).detach();

    android::sp<android::ProcessState> proc(android::ProcessState::self());
    proc->startThreadPool();

    android::sp<HybrisDroidDnsResolver> dns = new HybrisDroidDnsResolver();
    auto sm = android::defaultServiceManager();
    sm->addService(android::String16("dnsresolver"), dns);

    ALOGI("Registered 'dnsresolver' AIDL + /dev/socket/dnsproxyd bridge");
    android::IPCThreadState::self()->joinThreadPool();
    return 0;
}
