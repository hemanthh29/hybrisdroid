/*
 * HybrisDroid Container Camera2 Proxy Service — Step 3 (Full ICameraDeviceSession)
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Runs INSIDE the Android 14 LXC container with ZERO /dev/video* exposure.
 * Registers android.hardware.camera.provider@2.4::ICameraProvider/legacy/0
 * on the container's isolated hwbinder and forwards enumeration, metadata,
 * torch, and full Camera2 capture sessions + zero-copy dma-buf/fence FDs via
 * SCM_RIGHTS to the host-side hybrisdroid-camera-host daemon.
 */

#define LOG_TAG "hybrisdroid-camera-proxy"

#include "hybrisdroid_camera_proto.h"

#include <android/hardware/camera/common/1.0/types.h>
#include <android/hardware/camera/device/3.2/ICameraDevice.h>
#include <android/hardware/camera/device/3.2/ICameraDeviceCallback.h>
#include <android/hardware/camera/device/3.2/ICameraDeviceSession.h>
#include <android/hardware/camera/provider/2.4/ICameraProvider.h>
#include <android/hardware/camera/provider/2.4/ICameraProviderCallback.h>
#include <cutils/native_handle.h>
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
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>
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
using ::android::hardware::camera::device::V3_2::BufferCache;
using ::android::hardware::camera::device::V3_2::BufferStatus;
using ::android::hardware::camera::device::V3_2::CameraMetadata;
using ::android::hardware::camera::device::V3_2::CaptureRequest;
using ::android::hardware::camera::device::V3_2::CaptureResult;
using ::android::hardware::camera::device::V3_2::ErrorCode;
using ::android::hardware::camera::device::V3_2::HalStreamConfiguration;
using ::android::hardware::camera::device::V3_2::ICameraDevice;
using ::android::hardware::camera::device::V3_2::ICameraDeviceCallback;
using ::android::hardware::camera::device::V3_2::ICameraDeviceSession;
using ::android::hardware::camera::device::V3_2::MsgType;
using ::android::hardware::camera::device::V3_2::NotifyMsg;
using ::android::hardware::camera::device::V3_2::RequestTemplate;
using ::android::hardware::camera::device::V3_2::StreamConfiguration;
using ::android::hardware::camera::provider::V2_4::ICameraProvider;
using ::android::hardware::camera::provider::V2_4::ICameraProviderCallback;
using ::android::hardware::graphics::common::V1_0::PixelFormat;

static std::mutex g_active_cb_mu;
static sp<ICameraDeviceCallback> g_active_cb;

static void close_fds(const std::vector<int>& fds) {
    for (int f : fds) {
        if (f >= 0) close(f);
    }
}

class HostClient {
public:
    explicit HostClient(const char* sock_path) : sock_path_(sock_path) {}
    ~HostClient() {
        if (fd_ >= 0) close(fd_);
    }

    bool rpc(uint32_t op, const void* req, uint32_t req_len,
             const int* req_fds, size_t req_nfds,
             uint32_t* out_status, std::vector<uint8_t>* out_payload) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!ensure_connected()) return false;
        if (!hdcam::send_msg_fds(fd_, op, req, req_len, req_fds, req_nfds)) {
            reconnect_locked();
            if (!ensure_connected() ||
                !hdcam::send_msg_fds(fd_, op, req, req_len, req_fds, req_nfds)) {
                return false;
            }
        }
        hdcam::MsgHdr h{};
        std::vector<int> resp_fds;
        if (!hdcam::recv_msg_fds(fd_, &h, out_payload, &resp_fds)) {
            reconnect_locked();
            return false;
        }
        close_fds(resp_fds);
        *out_status = h.op;
        return true;
    }

    bool rpc(uint32_t op, const void* req, uint32_t req_len,
             uint32_t* out_status, std::vector<uint8_t>* out_payload) {
        return rpc(op, req, req_len, nullptr, 0, out_status, out_payload);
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

    std::string sock_path_;
    std::mutex mu_;
    int fd_ = -1;
};

void callback_client_loop(std::string cb_sock_path) {
    int cfd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (cfd < 0) {
        ALOGE("callback socket() failed: %s", strerror(errno));
        return;
    }
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, cb_sock_path.c_str(), sizeof(addr.sun_path) - 1);
    if (connect(cfd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        ALOGE("callback connect(%s) failed: %s", cb_sock_path.c_str(), strerror(errno));
        close(cfd);
        return;
    }
    ALOGI("callback stream connected to %s", cb_sock_path.c_str());
    for (;;) {
        hdcam::MsgHdr h{};
        std::vector<uint8_t> payload;
        std::vector<int> fds;
        if (!hdcam::recv_msg_fds(cfd, &h, &payload, &fds)) break;

        sp<ICameraDeviceCallback> cb;
        {
            std::lock_guard<std::mutex> lk(g_active_cb_mu);
            cb = g_active_cb;
        }
        if (cb == nullptr) {
            close_fds(fds);
            continue;
        }

        hdcam::BufReader r(payload.data(), payload.size());
        if (h.op == hdcam::CB_NOTIFY) {
            uint32_t count = r.u32();
            hidl_vec<NotifyMsg> msgs;
            msgs.resize(count);
            for (uint32_t i = 0; i < count && r.ok(); i++) {
                msgs[i].type = static_cast<MsgType>(r.u32());
                if (msgs[i].type == MsgType::ERROR) {
                    msgs[i].msg.error.frameNumber = r.u32();
                    msgs[i].msg.error.errorStreamId = r.i32();
                    msgs[i].msg.error.errorCode = static_cast<ErrorCode>(r.u32());
                } else {
                    msgs[i].msg.shutter.frameNumber = r.u32();
                    msgs[i].msg.shutter.timestamp = r.u64();
                }
            }
            if (r.ok()) (void)cb->notify(msgs).isOk();
        } else if (h.op == hdcam::CB_CAPTURE_RESULT) {
            uint32_t count = r.u32();
            size_t fd_idx = 0;
            std::vector<native_handle_t*> alloc_handles;
            hidl_vec<CaptureResult> results;
            results.resize(count);
            for (uint32_t i = 0; i < count && r.ok(); i++) {
                auto& res = results[i];
                res.frameNumber = r.u32();
                res.fmqResultSize = r.u32();
                std::vector<uint8_t> rmeta;
                r.read_bytes(&rmeta);
                if (!rmeta.empty()) res.result = rmeta;
                res.partialResult = r.u32();
                uint32_t nbufs = r.u32();
                res.outputBuffers.resize(nbufs);
                for (uint32_t j = 0; j < nbufs && r.ok(); j++) {
                    auto& b = res.outputBuffers[j];
                    b.streamId = r.i32();
                    b.bufferId = r.u64();
                    b.status = static_cast<BufferStatus>(r.u32());
                    uint8_t has_rel = r.u8();
                    if (has_rel && fd_idx < fds.size()) {
                        native_handle_t* nh = native_handle_create(1, 0);
                        if (nh) {
                            nh->data[0] = fds[fd_idx++];
                            alloc_handles.push_back(nh);
                            b.releaseFence.setTo(nh, false);
                        }
                    }
                }
                res.inputBuffer.streamId = r.i32();
                res.inputBuffer.bufferId = r.u64();
                res.inputBuffer.status = static_cast<BufferStatus>(r.u32());
            }
            if (r.ok()) (void)cb->processCaptureResult(results).isOk();
            for (native_handle_t* nh : alloc_handles) native_handle_delete(nh);
        }
        close_fds(fds);
    }
    close(cfd);
}

class ProxyCameraDeviceSession : public ICameraDeviceSession {
public:
    explicit ProxyCameraDeviceSession(HostClient* client) : client_(client) {}

    Return<void> constructDefaultRequestSettings(
        RequestTemplate type, constructDefaultRequestSettings_cb cb) override {
        uint32_t tmpl = static_cast<uint32_t>(type);
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        CameraMetadata meta;
        if (client_->rpc(hdcam::CMD_CONSTRUCT_DEFAULT_REQ, &tmpl, sizeof(tmpl), &st, &resp) &&
            st == static_cast<uint32_t>(Status::OK) && !resp.empty()) {
            meta.setToExternal(resp.data(), resp.size());
        }
        cb(static_cast<Status>(st), meta);
        return Void();
    }

    Return<void> configureStreams(
        const StreamConfiguration& cfg, configureStreams_cb cb) override {
        hdcam::BufWriter w;
        w.u32(static_cast<uint32_t>(cfg.streams.size()));
        w.u32(static_cast<uint32_t>(cfg.operationMode));
        for (size_t i = 0; i < cfg.streams.size(); i++) {
            const auto& s = cfg.streams[i];
            w.i32(s.id);
            w.u32(static_cast<uint32_t>(s.streamType));
            w.u32(s.width);
            w.u32(s.height);
            w.u32(static_cast<uint32_t>(s.format));
            w.u64(s.usage);
            w.u32(static_cast<uint32_t>(s.dataSpace));
            w.u32(static_cast<uint32_t>(s.rotation));
        }
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        HalStreamConfiguration hcfg{};
        if (client_->rpc(hdcam::CMD_CONFIGURE_STREAMS, w.ptr(), w.size(), &st, &resp) &&
            st == static_cast<uint32_t>(Status::OK)) {
            hdcam::BufReader r(resp.data(), resp.size());
            uint32_t n = r.u32();
            hcfg.streams.resize(n);
            for (uint32_t i = 0; i < n && r.ok(); i++) {
                auto& hs = hcfg.streams[i];
                hs.id = r.i32();
                hs.overrideFormat = static_cast<PixelFormat>(r.u32());
                hs.producerUsage = r.u64();
                hs.consumerUsage = r.u64();
                hs.maxBuffers = r.u32();
            }
        }
        cb(static_cast<Status>(st), hcfg);
        return Void();
    }

    Return<void> getCaptureRequestMetadataQueue(getCaptureRequestMetadataQueue_cb cb) override {
        ::android::hardware::MQDescriptorSync<uint8_t> empty;
        cb(empty);
        return Void();
    }

    Return<void> getCaptureResultMetadataQueue(getCaptureResultMetadataQueue_cb cb) override {
        ::android::hardware::MQDescriptorSync<uint8_t> empty;
        cb(empty);
        return Void();
    }

    Return<void> processCaptureRequest(
        const hidl_vec<CaptureRequest>& requests,
        const hidl_vec<BufferCache>& /*cachesToRemove*/,
        processCaptureRequest_cb cb) override {
        hdcam::BufWriter w;
        std::vector<int> fds;
        w.u32(static_cast<uint32_t>(requests.size()));
        for (size_t i = 0; i < requests.size(); i++) {
            const auto& cr = requests[i];
            w.u32(cr.frameNumber);
            w.bytes(cr.settings.data(), cr.settings.size());
            w.u32(static_cast<uint32_t>(cr.outputBuffers.size()));
            for (size_t j = 0; j < cr.outputBuffers.size(); j++) {
                const auto& b = cr.outputBuffers[j];
                w.i32(b.streamId);
                w.u64(b.bufferId);
                w.u32(static_cast<uint32_t>(b.status));
                const native_handle_t* nh = b.buffer.getNativeHandle();
                if (nh) {
                    w.u32(static_cast<uint32_t>(nh->numFds));
                    w.u32(static_cast<uint32_t>(nh->numInts));
                    for (int k = 0; k < nh->numFds; k++) fds.push_back(nh->data[k]);
                    for (int k = 0; k < nh->numInts; k++) w.i32(nh->data[nh->numFds + k]);
                } else {
                    w.u32(0);
                    w.u32(0);
                }
                const native_handle_t* ah = b.acquireFence.getNativeHandle();
                if (ah && ah->numFds > 0 && fds.size() < hdcam::kMaxMsgFds) {
                    w.u8(1);
                    fds.push_back(ah->data[0]);
                } else {
                    w.u8(0);
                }
            }
        }
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        uint32_t processed = 0;
        if (client_->rpc(hdcam::CMD_PROCESS_CAPTURE_REQ, w.ptr(), w.size(),
                         fds.data(), fds.size(), &st, &resp) &&
            resp.size() >= sizeof(uint32_t)) {
            memcpy(&processed, resp.data(), sizeof(uint32_t));
        }
        cb(static_cast<Status>(st), processed);
        return Void();
    }

    Return<Status> flush() override {
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        client_->rpc(hdcam::CMD_FLUSH, nullptr, 0, &st, &resp);
        return static_cast<Status>(st);
    }

    Return<void> close() override {
        {
            std::lock_guard<std::mutex> lk(g_active_cb_mu);
            g_active_cb = nullptr;
        }
        uint32_t st = static_cast<uint32_t>(Status::OK);
        std::vector<uint8_t> resp;
        client_->rpc(hdcam::CMD_CLOSE, nullptr, 0, &st, &resp);
        return Void();
    }

private:
    HostClient* client_;
};

class ProxyCameraDevice : public ICameraDevice {
public:
    ProxyCameraDevice(HostClient* client, std::string name, std::string cb_sock_path)
        : client_(client), name_(std::move(name)), cb_sock_path_(std::move(cb_sock_path)) {}

    Return<void> getResourceCost(getResourceCost_cb cb) override {
        CameraResourceCost rc{};
        rc.resourceCost = 100;
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        if (client_->rpc(hdcam::CMD_GET_RESOURCE_COST, name_.data(),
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
        if (client_->rpc(hdcam::CMD_GET_CHARS, name_.data(),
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
        if (!client_->rpc(hdcam::CMD_SET_TORCH, req.data(),
                          static_cast<uint32_t>(req.size()), &st, &resp)) {
            return Status::INTERNAL_ERROR;
        }
        return static_cast<Status>(st);
    }

    Return<void> open(const sp<ICameraDeviceCallback>& callback, open_cb cb) override {
        {
            std::lock_guard<std::mutex> lk(g_active_cb_mu);
            g_active_cb = callback;
        }
        // Start callback client right as CMD_OPEN runs so host accept() pairs immediately.
        std::thread cb_thr(callback_client_loop, cb_sock_path_);
        cb_thr.detach();
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        if (!client_->rpc(hdcam::CMD_OPEN, name_.data(),
                          static_cast<uint32_t>(name_.size()), &st, &resp) ||
            st != static_cast<uint32_t>(Status::OK)) {
            std::lock_guard<std::mutex> lk(g_active_cb_mu);
            g_active_cb = nullptr;
            cb(static_cast<Status>(st), nullptr);
            return Void();
        }
        sp<ICameraDeviceSession> sess = new ProxyCameraDeviceSession(client_);
        cb(Status::OK, sess);
        return Void();
    }

    Return<void> dumpState(const hidl_handle& /*fd*/) override {
        return Void();
    }

private:
    HostClient* client_;
    std::string name_;
    std::string cb_sock_path_;
};

class ProxyCameraProvider : public ICameraProvider {
public:
    ProxyCameraProvider(HostClient* client, std::string cb_sock_path)
        : client_(client), cb_sock_path_(std::move(cb_sock_path)) {}

    Return<Status> setCallback(const sp<ICameraProviderCallback>& cb) override {
        std::lock_guard<std::mutex> lk(mu_);
        cb_ = cb;
        return Status::OK;
    }

    Return<void> getVendorTags(getVendorTags_cb cb) override {
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        hidl_vec<VendorTagSection> secs;
        if (!client_->rpc(hdcam::CMD_GET_VENDOR_TAGS, nullptr, 0, &st, &resp) ||
            st != static_cast<uint32_t>(Status::OK)) {
            cb(Status::OK, secs);
            return Void();
        }
        hdcam::BufReader r(resp.data(), resp.size());
        uint32_t nsec = r.u32();
        secs.resize(nsec);
        for (uint32_t i = 0; i < nsec && r.ok(); i++) {
            std::vector<uint8_t> sname;
            if (!r.read_bytes(&sname)) break;
            secs[i].sectionName = std::string(reinterpret_cast<const char*>(sname.data()), sname.size());
            uint32_t ntags = r.u32();
            secs[i].tags.resize(ntags);
            for (uint32_t j = 0; j < ntags && r.ok(); j++) {
                secs[i].tags[j].tagId = r.u32();
                std::vector<uint8_t> tname;
                if (!r.read_bytes(&tname)) break;
                secs[i].tags[j].tagName = std::string(reinterpret_cast<const char*>(tname.data()), tname.size());
                secs[i].tags[j].tagType = static_cast<android::hardware::camera::common::V1_0::CameraMetadataType>(r.u32());
            }
        }
        cb(Status::OK, secs);
        return Void();
    }

    Return<void> getCameraIdList(getCameraIdList_cb cb) override {
        uint32_t st = static_cast<uint32_t>(Status::INTERNAL_ERROR);
        std::vector<uint8_t> resp;
        hidl_vec<hidl_string> out;
        if (!client_->rpc(hdcam::CMD_LIST_CAMERAS, nullptr, 0, &st, &resp) ||
            st != static_cast<uint32_t>(Status::OK) || resp.size() < sizeof(uint32_t)) {
            cb(Status::INTERNAL_ERROR, out);
            return Void();
        }
        hdcam::BufReader r(resp.data(), resp.size());
        uint32_t count = r.u32();
        std::vector<std::string> names;
        for (uint32_t i = 0; i < count && r.ok(); i++) {
            std::vector<uint8_t> s;
            if (r.read_bytes(&s)) {
                names.emplace_back(reinterpret_cast<const char*>(s.data()), s.size());
            }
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
        sp<ICameraDevice> dev = new ProxyCameraDevice(client_, name.c_str(), cb_sock_path_);
        cb(Status::OK, dev);
        return Void();
    }

private:
    HostClient* client_;
    std::string cb_sock_path_;
    std::mutex mu_;
    sp<ICameraProviderCallback> cb_;
};

}  // namespace

int main(int argc, char** argv) {
    const char* sock_path = (argc >= 2) ? argv[1] : "/dev/socket/hybrisdroid_camera_proxy";
    std::string cb_sock_path = std::string(sock_path) + ".cb";

    HostClient client(sock_path);
    configureRpcThreadpool(4, true);
    sp<ICameraProvider> prov = new ProxyCameraProvider(&client, cb_sock_path);
    ::android::status_t st = prov->registerAsService("legacy/0");
    if (st != ::android::OK) {
        ALOGE("registerAsService(legacy/0) failed: %d", st);
        return 1;
    }
    ALOGI("Registered container ICameraProvider/legacy/0 proxy (Step 3 session+dma-buf) -> %s",
          sock_path);
    joinRpcThreadpool();
    return 0;
}
