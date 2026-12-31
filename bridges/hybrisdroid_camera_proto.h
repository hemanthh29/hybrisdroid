/*
 * HybrisDroid Camera2 Proxy Wire Protocol (shared host <-> container header)
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */
#pragma once

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace hdcam {

constexpr uint32_t kMaxPayloadBytes = 16U * 1024U * 1024U;
constexpr size_t kMaxMsgFds = 32;

enum ProxyCmd : uint32_t {
    CMD_PING = 1,
    CMD_LIST_CAMERAS = 2,
    CMD_GET_CHARS = 3,
    CMD_GET_RESOURCE_COST = 4,
    CMD_SET_TORCH = 5,
    // Step 3: ICameraDeviceSession forwarding
    CMD_OPEN = 6,
    CMD_CONSTRUCT_DEFAULT_REQ = 7,
    CMD_CONFIGURE_STREAMS = 8,
    CMD_PROCESS_CAPTURE_REQ = 9,
    CMD_FLUSH = 10,
    CMD_CLOSE = 11,
    CMD_GET_VENDOR_TAGS = 12,
};

enum CallbackCmd : uint32_t {
    CB_NOTIFY = 101,
    CB_CAPTURE_RESULT = 102,
};

struct MsgHdr {
    uint32_t op;
    uint32_t len;
    uint32_t nfds;
};

class BufWriter {
public:
    void u8(uint8_t v) { data_.push_back(v); }
    void u32(uint32_t v) { raw(&v, sizeof(v)); }
    void i32(int32_t v) { raw(&v, sizeof(v)); }
    void u64(uint64_t v) { raw(&v, sizeof(v)); }
    void f32(float v) { raw(&v, sizeof(v)); }
    void bytes(const void* p, size_t n) {
        u32(static_cast<uint32_t>(n));
        if (n > 0) raw(p, n);
    }
    void raw(const void* p, size_t n) {
        size_t off = data_.size();
        data_.resize(off + n);
        memcpy(data_.data() + off, p, n);
    }
    const std::vector<uint8_t>& buf() const { return data_; }
    uint32_t size() const { return static_cast<uint32_t>(data_.size()); }
    const uint8_t* ptr() const { return data_.data(); }

private:
    std::vector<uint8_t> data_;
};

class BufReader {
public:
    BufReader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    bool ok() const { return ok_; }
    size_t rem() const { return n_ - off_; }
    uint8_t u8() { uint8_t v = 0; read(&v, 1); return v; }
    uint32_t u32() { uint32_t v = 0; read(&v, 4); return v; }
    int32_t i32() { int32_t v = 0; read(&v, 4); return v; }
    uint64_t u64() { uint64_t v = 0; read(&v, 8); return v; }
    float f32() { float v = 0; read(&v, 4); return v; }
    bool read_bytes(std::vector<uint8_t>* out) {
        uint32_t len = u32();
        if (!ok_ || len > rem()) { ok_ = false; return false; }
        out->resize(len);
        if (len > 0) {
            memcpy(out->data(), p_ + off_, len);
            off_ += len;
        }
        return true;
    }

private:
    void read(void* dst, size_t sz) {
        if (!ok_ || off_ + sz > n_) { ok_ = false; return; }
        memcpy(dst, p_ + off_, sz);
        off_ += sz;
    }
    const uint8_t* p_;
    size_t n_;
    size_t off_ = 0;
    bool ok_ = true;
};

inline bool write_exact(int fd, const void* buf, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(buf);
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if (n > 0) sent += static_cast<size_t>(n);
        else if (n < 0 && errno == EINTR) continue;
        else return false;
    }
    return true;
}

inline bool read_exact(int fd, void* buf, size_t len) {
    uint8_t* p = static_cast<uint8_t*>(buf);
    size_t got = 0;
    while (got < len) {
        ssize_t n = recv(fd, p + got, len - got, 0);
        if (n > 0) got += static_cast<size_t>(n);
        else if (n < 0 && errno == EINTR) continue;
        else return false;
    }
    return true;
}

inline bool send_msg_fds(int fd, uint32_t op, const void* payload, uint32_t len,
                         const int* fds, size_t nfds) {
    if (nfds > kMaxMsgFds) return false;
    MsgHdr h{op, len, static_cast<uint32_t>(nfds)};
    if (nfds == 0) {
        if (!write_exact(fd, &h, sizeof(h))) return false;
        return len == 0 || write_exact(fd, payload, len);
    }

    struct iovec iov{};
    iov.iov_base = &h;
    iov.iov_len = sizeof(h);

    alignas(struct cmsghdr) char cbuf[CMSG_SPACE(sizeof(int) * kMaxMsgFds)];
    memset(cbuf, 0, sizeof(cbuf));
    struct msghdr msg{};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cbuf;
    msg.msg_controllen = CMSG_SPACE(sizeof(int) * nfds);

    struct cmsghdr* cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int) * nfds);
    memcpy(CMSG_DATA(cmsg), fds, sizeof(int) * nfds);

    ssize_t s = -1;
    do {
        s = sendmsg(fd, &msg, MSG_NOSIGNAL);
    } while (s < 0 && errno == EINTR);
    if (s != static_cast<ssize_t>(sizeof(h))) return false;
    return len == 0 || write_exact(fd, payload, len);
}

inline bool recv_msg_fds(int fd, MsgHdr* hdr, std::vector<uint8_t>* payload,
                         std::vector<int>* out_fds) {
    out_fds->clear();
    struct iovec iov{};
    iov.iov_base = hdr;
    iov.iov_len = sizeof(*hdr);

    alignas(struct cmsghdr) char cbuf[CMSG_SPACE(sizeof(int) * kMaxMsgFds)];
    memset(cbuf, 0, sizeof(cbuf));
    struct msghdr msg{};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cbuf;
    msg.msg_controllen = sizeof(cbuf);

    ssize_t r = -1;
    do {
        r = recvmsg(fd, &msg, 0);
    } while (r < 0 && errno == EINTR);
    if (r <= 0) return false;
    if (static_cast<size_t>(r) < sizeof(*hdr)) {
        if (!read_exact(fd, reinterpret_cast<uint8_t*>(hdr) + r, sizeof(*hdr) - r)) {
            return false;
        }
    }
    for (struct cmsghdr* c = CMSG_FIRSTHDR(&msg); c != nullptr; c = CMSG_NXTHDR(&msg, c)) {
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
            size_t cnt = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            const int* fds = reinterpret_cast<const int*>(CMSG_DATA(c));
            out_fds->insert(out_fds->end(), fds, fds + cnt);
        }
    }
    if (hdr->len > kMaxPayloadBytes) {
        for (int f : *out_fds) close(f);
        out_fds->clear();
        return false;
    }
    payload->resize(hdr->len);
    if (hdr->len > 0 && !read_exact(fd, payload->data(), hdr->len)) {
        for (int f : *out_fds) close(f);
        out_fds->clear();
        return false;
    }
    return true;
}

}  // namespace hdcam
