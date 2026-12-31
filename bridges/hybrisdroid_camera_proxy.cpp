/*
 * HybrisDroid Container Camera2 Proxy Service — Step 2 (AppSupport-style)
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Runs INSIDE the Android 14 LXC container with ZERO /dev/video* exposure.
 * Registers android.hardware.camera.provider@2.4::ICameraProvider/legacy/0
 * on the container's isolated hwbinder and forwards enumeration, full
 * CameraCharacteristics metadata, resource costs, and torch control to the
 * host-side hybrisdroid-camera-host daemon over a private Unix socket.
 *
 * Step 3 adds ICameraDeviceSession + SCM_RIGHTS dma-buf frame forwarding.
 */

#define LOG_TAG "hybrisdroid-camera-proxy"

#include <android/hardware/camera/common/1.0/types.h>
#include <android/hardware/camera/device/3.2/ICameraDevice.h>
#include <android/hardware/camera/device/3.2/ICameraDeviceCallback.h>
#include <android/hardware/camera/device/3.2/ICameraDeviceSession.h>
#include <android/hardware/camera/provider/2.4/ICameraProvider.h>
#include <android/hardware/camera/provider/2.4/ICameraProviderCallback.h>
#include <hidl/HidlSupport.h>
#include <hidl/HidlTransportSupport.h>
#include <hidl/Status.h>
#include <log/log.h>

#include <errno.h>
#include <mutex>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace {

using ::android::sp;
using ::android::hardware::configureRpcThreadpool;
using ::android::hardware::hidl_handle;
using ::android::hardware::hidl_string;
using ::android::hardware::hidl_vec;
using ::android::hardware::joinRpcThreadpool;
using ::android::hardware::Return;
using ::android::hardware::Void;
using ::android::hardware::camera::common::V1_0::CameraResourceCost;
using ::android::hardware::camera::common::V1_0::Status;
using ::android::hardware::camera::common::V1_0::TorchMode;
using ::android::hardware::camera::common::V1_0::VendorTagSection;
using ::android::hardware::camera::device::V3_2::CameraMetadata;
using ::android::hardware::camera::device::V3_2::ICameraDevice;
using ::android::hardware::camera::device::V3_2::ICameraDeviceCallback;
using ::android::hardware::camera::device::V3_2::ICameraDeviceSession;
using ::android::hardware::camera::provider::V2_4::ICameraProvider;
using ::android::hardware::camera::provider::V2_4::ICameraProviderCallback;

enum ProxyCmd : uint32_t {
    CMD_PING = 1,
    CMD_LIST_CAMERAS = 2,
    CMD_GET_CHARS = 3,
    CMD_GET_RESOURCE_COST = 4,
    CMD_SET_TORCH = 5,
};

struct MsgHdr {
    uint32_t op;
    uint32_t len;
};

class HostClient {
public:
    explicit HostClient(const char* sock_path) : sock_path_(sock_path) {}
    ~HostClient() {
        if (fd_ >= 0) close(fd_);
    }

    bool rpc(uint32_t op, const void* req, uint32_t req_len,
             uint32_t* out_status, std::vector<uint8_t>* out_payload) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!ensure_connected()) return false;
        if (!send_all(op, req, req_len)) {
            reconnect_locked();
            if (!ensure_connected() || !send_all(op, req, req_len)) return false;
        }
        MsgHdr h{};
        if (!read_exact(&h, sizeof(h))) {
            reconnect_locked();
            return false;
        }
        if (h.len > (8U * 1024U * 1024U)) {
            reconnect_locked();
            return false;
        }
        out_payload->resize(h.len);
        if (h.len > 0 && !read_exact(out_payload->data(), h.len)) {
            reconnect_locked();
            return false;
        }
        *out_status = h.op;
        return true;
    }

private:
    bool ensure_connected() {
        if (fd_ >= 0) return true;
        int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) return false;
        struct sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        strncpy(addr.sun_path, sock_path_.c_str(), sizeof(addr.sun_path) - 1);
        if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
            close(fd);
            return false;
        }
        fd_ = fd;
        return true;
    }

    void reconnect_locked() {
        if (fd_ >= 0) {
            close(fd_);
            fd_ = -1;
        }
    }

    bool write_exact(const void* buf, size_t len) {
        const uint8_t* p = static_cast<const uint8_t*>(buf);
        size_t sent = 0;
        while (sent < len) {
            ssize_t n = send(fd_, p + sent, len - sent, MSG_NOSIGNAL);
            if (n > 0) sent += static_cast<size_t>(n);
            else if (n < 0 && errno == EINTR) continue;
            else return false;
        }
        return true;
    }

    bool send_all(uint32_t op, const void* req, uint32_t len) {
        MsgHdr h{op, len};
        if (!write_exact(&h, sizeof(h))) return false;
        if (len > 0 && !write_exact(req, len)) return false;
        return true;
    }

    bool read_exact(void* buf, size_t len) {
        uint8_t* p = static_cast<uint8_t*>(buf);
        size_t got = 0;
        while (got < len) {
            ssize_t n = recv(fd_, p + got, len - got, 0);
            if (n > 0) got += static_cast<size_t>(n);
            else if (n < 0 && errno == EINTR) continue;
            else return false;
        }
        return true;
    }

    std::string sock_path_;
    std::mutex mu_;
    int fd_ = -1;
};

class ProxyCameraDevice : public ICameraDevice {
public:
    ProxyCameraDevice(HostClient* client, std::string name)
        : client_(client), name_(std::move(name)) {}

    Return<void> getResourceCost(getResourceCost_cb cb) override {
        CameraResourceCost rc{};
        rc.resourceCost = 100;
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        if (client_->rpc(CMD_GET_RESOURCE_COST, name_.data(),
                         static_cast<uint32_t>(name_.size()), &st, &resp) &&
            resp.size() >= sizeof(uint32_t)) {
            uint32_t cost = 100;
            memcpy(&cost, resp.data(), sizeof(uint32_t));
            rc.resourceCost = cost;
        }
        cb(static_cast<Status>(st), rc);
        return Void();
    }

    Return<void> getCameraCharacteristics(getCameraCharacteristics_cb cb) override {
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        CameraMetadata meta;
        if (client_->rpc(CMD_GET_CHARS, name_.data(),
                         static_cast<uint32_t>(name_.size()), &st, &resp) &&
            st == static_cast<uint32_t>(Status::OK) && !resp.empty()) {
            meta.setToExternal(resp.data(), resp.size());
            cb(Status::OK, meta);
            return Void();
        }
        cb(static_cast<Status>(st), meta);
        return Void();
    }

    Return<Status> setTorchMode(TorchMode mode) override {
        std::vector<uint8_t> req;
        req.reserve(1 + name_.size());
        req.push_back(mode == TorchMode::ON ? 1 : 0);
        req.insert(req.end(), name_.begin(), name_.end());
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        if (!client_->rpc(CMD_SET_TORCH, req.data(),
                          static_cast<uint32_t>(req.size()), &st, &resp)) {
            return Status::INTERNAL_ERROR;
        }
        return static_cast<Status>(st);
    }

    Return<void> open(const sp<ICameraDeviceCallback>& /*callback*/, open_cb cb) override {
        // Step 3 wires up ICameraDeviceSession + SCM_RIGHTS dma-buf forwarding.
        ALOGI("open(%s): session forwarding pending Step 3", name_.c_str());
        cb(Status::CAMERA_IN_USE, nullptr);
        return Void();
    }

    Return<void> dumpState(const hidl_handle& /*fd*/) override {
        return Void();
    }

private:
    HostClient* client_;
    std::string name_;
};

class ProxyCameraProvider : public ICameraProvider {
public:
    explicit ProxyCameraProvider(HostClient* client) : client_(client) {}

    Return<Status> setCallback(const sp<ICameraProviderCallback>& cb) override {
        std::lock_guard<std::mutex> lk(mu_);
        cb_ = cb;
        return Status::OK;
    }

    Return<void> getVendorTags(getVendorTags_cb cb) override {
        hidl_vec<VendorTagSection> empty;
        cb(Status::OK, empty);
        return Void();
    }

    Return<void> getCameraIdList(getCameraIdList_cb cb) override {
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        hidl_vec<hidl_string> out;
        if (!client_->rpc(CMD_LIST_CAMERAS, nullptr, 0, &st, &resp) ||
            st != static_cast<uint32_t>(Status::OK) || resp.size() < sizeof(uint32_t)) {
            cb(Status::INTERNAL_ERROR, out);
            return Void();
        }
        uint32_t count = 0;
        memcpy(&count, resp.data(), sizeof(uint32_t));
        size_t off = sizeof(uint32_t);
        std::vector<std::string> names;
        for (uint32_t i = 0; i < count && off + sizeof(uint32_t) <= resp.size(); i++) {
            uint32_t slen = 0;
            memcpy(&slen, resp.data() + off, sizeof(uint32_t));
            off += sizeof(uint32_t);
            if (off + slen > resp.size()) break;
            names.emplace_back(reinterpret_cast<const char*>(resp.data() + off), slen);
            off += slen;
        }
        out.resize(names.size());
        for (size_t i = 0; i < names.size(); i++) {
            out[i] = names[i];
        }
        cb(Status::OK, out);
        return Void();
    }

    Return<void> isSetTorchModeSupported(isSetTorchModeSupported_cb cb) override {
        cb(Status::OK, true);
        return Void();
    }

    Return<void> getCameraDeviceInterface_V1_x(
        const hidl_string& /*name*/, getCameraDeviceInterface_V1_x_cb cb) override {
        cb(Status::METHOD_NOT_SUPPORTED, nullptr);
        return Void();
    }

    Return<void> getCameraDeviceInterface_V3_x(
        const hidl_string& name, getCameraDeviceInterface_V3_x_cb cb) override {
        sp<ICameraDevice> dev = new ProxyCameraDevice(client_, name.c_str());
        cb(Status::OK, dev);
        return Void();
    }

private:
    HostClient* client_;
    std::mutex mu_;
    sp<ICameraProviderCallback> cb_;
};

}  // namespace

int main(int argc, char** argv) {
    const char* sock_path = (argc >= 2) ? argv[1] : "/dev/socket/hybrisdroid_camera_proxy";
    HostClient client(sock_path);

    configureRpcThreadpool(4, true);
    sp<ICameraProvider> prov = new ProxyCameraProvider(&client);
    ::android::status_t st = prov->registerAsService("legacy/0");
    if (st != ::android::OK) {
        ALOGE("registerAsService(legacy/0) failed: %d", st);
        return 1;
    }
    ALOGI("Registered container ICameraProvider/legacy/0 proxy -> %s", sock_path);
    joinRpcThreadpool();
    return 0;
}
