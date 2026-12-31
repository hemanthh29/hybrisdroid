/*
 * HybrisDroid Host Camera2 Proxy Daemon — Step 3 (Full ICameraDeviceSession)
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Connects directly to Sailfish OS's always-on host
 * android.hardware.camera.provider@2.4::ICameraProvider/legacy/0 over
 * /dev/hwbinder (ZERO provider stop/restart, ZERO /dev/video* exposure in
 * the container!) and forwards enumeration, metadata, torch, and full
 * Camera2 capture sessions + zero-copy dma-buf/fence FDs via SCM_RIGHTS.
 */

#define LOG_TAG "hybrisdroid-camera-host"

#include "hybrisdroid_camera_proto.h"

#include <android/hardware/camera/common/1.0/types.h>
#include <android/hardware/camera/device/3.2/ICameraDevice.h>
#include <android/hardware/camera/device/3.2/ICameraDeviceCallback.h>
#include <android/hardware/camera/device/3.2/ICameraDeviceSession.h>
#include <android/hardware/camera/provider/2.4/ICameraProvider.h>
#include <cutils/native_handle.h>
#include <fmq/MessageQueue.h>
#include <hidl/HidlSupport.h>
#include <hidl/HidlTransportSupport.h>
#include <hidl/Status.h>
#include <log/log.h>

#include <errno.h>
#include <fcntl.h>
#include <mutex>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace {

using ::android::sp;
using ::android::hardware::hidl_handle;
using ::android::hardware::hidl_string;
using ::android::hardware::hidl_vec;
using ::android::hardware::Return;
using ::android::hardware::Void;
using ::android::hardware::camera::common::V1_0::CameraResourceCost;
using ::android::hardware::camera::common::V1_0::Status;
using ::android::hardware::camera::common::V1_0::TorchMode;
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
using ::android::hardware::camera::device::V3_2::Stream;
using ::android::hardware::camera::device::V3_2::StreamBuffer;
using ::android::hardware::camera::device::V3_2::StreamConfiguration;
using ::android::hardware::camera::device::V3_2::StreamConfigurationMode;
using ::android::hardware::camera::device::V3_2::StreamRotation;
using ::android::hardware::camera::device::V3_2::StreamType;
using ::android::hardware::camera::provider::V2_4::ICameraProvider;
using ::android::hardware::graphics::common::V1_0::Dataspace;
using ::android::hardware::graphics::common::V1_0::PixelFormat;

static volatile sig_atomic_t g_running = 1;
static void on_sig(int) { g_running = 0; }

using ::android::hardware::kSynchronizedReadWrite;
using ::android::hardware::MessageQueue;
using ::android::hardware::MQDescriptorSync;
using RequestMetadataQueue = MessageQueue<uint8_t, kSynchronizedReadWrite>;

static std::mutex g_cb_mu;
static int g_cb_fd = -1;
static std::mutex g_mq_mu;
static std::unique_ptr<RequestMetadataQueue> g_req_mq;
static std::unique_ptr<RequestMetadataQueue> g_res_mq;

static void close_fds(const std::vector<int>& fds) {
    for (int f : fds) {
        if (f >= 0) close(f);
    }
}

static native_handle_t* make_native_handle(const std::vector<int>& fds, size_t fd_off,
                                           uint32_t nfds, const std::vector<int32_t>& ints) {
    native_handle_t* h = native_handle_create(static_cast<int>(nfds), static_cast<int>(ints.size()));
    if (!h) return nullptr;
    for (uint32_t i = 0; i < nfds; i++) {
        h->data[i] = fds[fd_off + i];
    }
    for (size_t i = 0; i < ints.size(); i++) {
        h->data[nfds + i] = ints[i];
    }
    return h;
}

class HostCbBridge : public ICameraDeviceCallback {
public:
    Return<void> processCaptureResult(const hidl_vec<CaptureResult>& results) override {
        hdcam::BufWriter w;
        std::vector<int> fds;
        w.u32(static_cast<uint32_t>(results.size()));
        for (size_t i = 0; i < results.size(); i++) {
            const auto& r = results[i];
            w.u32(r.frameNumber);
            // Pull result metadata from host FMQ if present, otherwise use inline result
            if (r.fmqResultSize > 0) {
                std::vector<uint8_t> res_buf(r.fmqResultSize);
                bool got = false;
                {
                    std::lock_guard<std::mutex> lk(g_mq_mu);
                    if (g_res_mq && g_res_mq->read(res_buf.data(), r.fmqResultSize)) {
                        got = true;
                    }
                }
                w.u32(0);  // container proxy expects inline metadata bytes
                if (got) w.bytes(res_buf.data(), res_buf.size());
                else w.bytes(nullptr, 0);
            } else {
                w.u32(0);
                w.bytes(r.result.data(), r.result.size());
            }
            w.u32(r.partialResult);
            w.u32(static_cast<uint32_t>(r.outputBuffers.size()));
            for (size_t j = 0; j < r.outputBuffers.size(); j++) {
                const auto& b = r.outputBuffers[j];
                w.i32(b.streamId);
                w.u64(b.bufferId);
                w.u32(static_cast<uint32_t>(b.status));
                int rfd = (b.releaseFence.getNativeHandle() &&
                           b.releaseFence.getNativeHandle()->numFds > 0)
                              ? b.releaseFence.getNativeHandle()->data[0]
                              : -1;
                if (rfd >= 0 && fds.size() < hdcam::kMaxMsgFds) {
                    w.u8(1);
                    fds.push_back(rfd);
                } else {
                    w.u8(0);
                }
            }
            // Input buffer metadata (rarely used for standard preview/photo)
            w.i32(r.inputBuffer.streamId);
            w.u64(r.inputBuffer.bufferId);
            w.u32(static_cast<uint32_t>(r.inputBuffer.status));
        }
        std::lock_guard<std::mutex> lk(g_cb_mu);
        if (g_cb_fd >= 0) {
            if (!hdcam::send_msg_fds(g_cb_fd, hdcam::CB_CAPTURE_RESULT, w.ptr(), w.size(),
                                     fds.data(), fds.size())) {
                close(g_cb_fd);
                g_cb_fd = -1;
            }
        }
        return Void();
    }

    Return<void> notify(const hidl_vec<NotifyMsg>& msgs) override {
        hdcam::BufWriter w;
        w.u32(static_cast<uint32_t>(msgs.size()));
        for (size_t i = 0; i < msgs.size(); i++) {
            const auto& m = msgs[i];
            w.u32(static_cast<uint32_t>(m.type));
            if (m.type == MsgType::ERROR) {
                w.u32(m.msg.error.frameNumber);
                w.i32(m.msg.error.errorStreamId);
                w.u32(static_cast<uint32_t>(m.msg.error.errorCode));
            } else {
                w.u32(m.msg.shutter.frameNumber);
                w.u64(m.msg.shutter.timestamp);
            }
        }
        std::lock_guard<std::mutex> lk(g_cb_mu);
        if (g_cb_fd >= 0) {
            if (!hdcam::send_msg_fds(g_cb_fd, hdcam::CB_NOTIFY, w.ptr(), w.size(), nullptr, 0)) {
                close(g_cb_fd);
                g_cb_fd = -1;
            }
        }
        return Void();
    }
};

sp<ICameraProvider> connect_host_provider() {
    return ICameraProvider::getService("legacy/0");
}

std::vector<std::string> get_camera_ids(const sp<ICameraProvider>& prov) {
    std::vector<std::string> ids;
    prov->getCameraIdList([&ids](Status st, const hidl_vec<hidl_string>& list) {
        if (st != Status::OK) return;
        for (size_t i = 0; i < list.size(); i++) {
            ids.emplace_back(list[i].c_str());
        }
    });
    return ids;
}

sp<ICameraDevice> get_device_v3(const sp<ICameraProvider>& prov, const std::string& name) {
    sp<ICameraDevice> dev;
    prov->getCameraDeviceInterface_V3_x(
        name, [&dev](Status st, const sp<ICameraDevice>& d) {
            if (st == Status::OK) dev = d;
        });
    return dev;
}

int run_probe() {
    sp<ICameraProvider> prov = connect_host_provider();
    if (prov == nullptr) {
        fprintf(stderr, "ERROR: host ICameraProvider/legacy/0 not found on /dev/hwbinder\n");
        return 1;
    }
    auto ids = get_camera_ids(prov);
    printf("Host ICameraProvider/legacy/0 connected: %zu camera(s)\n", ids.size());
    for (const auto& id : ids) {
        sp<ICameraDevice> dev = get_device_v3(prov, id);
        if (dev == nullptr) {
            printf("  [%s] V3_x interface unavailable\n", id.c_str());
            continue;
        }
        size_t meta_bytes = 0;
        Status c_st = Status::INTERNAL_ERROR;
        dev->getCameraCharacteristics([&](Status st, const CameraMetadata& meta) {
            c_st = st;
            meta_bytes = meta.size();
        });
        uint32_t cost = 0;
        size_t conflicts = 0;
        dev->getResourceCost([&](Status st, const CameraResourceCost& rc) {
            if (st == Status::OK) {
                cost = rc.resourceCost;
                conflicts = rc.conflictingDevices.size();
            }
        });
        bool torch = false;
        prov->isSetTorchModeSupported([&torch](Status st, bool supported) {
            if (st == Status::OK) torch = supported;
        });
        printf("  [%s] status=%u metadata=%zuB cost=%u conflicts=%zu torch=%d\n",
               id.c_str(), static_cast<uint32_t>(c_st), meta_bytes, cost, conflicts, torch ? 1 : 0);
    }
    return 0;
}

int bind_unix_server(const char* path) {
    unlink(path);
    int srv = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (srv < 0) return -1;
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
    if (bind(srv, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(srv);
        return -1;
    }
    chmod(path, 0660);
    if (listen(srv, 4) != 0) {
        close(srv);
        return -1;
    }
    return srv;
}

static void clear_buffer_cache(std::unordered_map<uint64_t, native_handle_t*>& cache) {
    for (auto& kv : cache) {
        if (kv.second) {
            native_handle_close(kv.second);
            native_handle_delete(kv.second);
        }
    }
    cache.clear();
}

static inline uint64_t buf_key(int32_t stream_id, uint64_t buf_id) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(stream_id)) << 32) ^ buf_id;
}

void handle_client(int fd, int cb_srv, sp<ICameraProvider>& prov) {
    sp<ICameraDeviceSession> session;
    sp<HostCbBridge> host_cb = new HostCbBridge();
    std::unordered_map<uint64_t, native_handle_t*> buf_cache;
    std::vector<uint8_t> last_cfg_req;
    std::vector<uint8_t> last_cfg_resp;
    uint32_t req_count_logged = 0;

    while (g_running) {
        hdcam::MsgHdr h{};
        std::vector<uint8_t> req;
        std::vector<int> fds;
        if (!hdcam::recv_msg_fds(fd, &h, &req, &fds)) break;

        switch (h.op) {
            case hdcam::CMD_PING:
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::OK), nullptr, 0, nullptr, 0);
                break;

            case hdcam::CMD_LIST_CAMERAS: {
                auto ids = get_camera_ids(prov);
                hdcam::BufWriter w;
                w.u32(static_cast<uint32_t>(ids.size()));
                for (const auto& id : ids) w.bytes(id.data(), id.size());
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::OK), w.ptr(), w.size(), nullptr, 0);
                break;
            }

            case hdcam::CMD_GET_VENDOR_TAGS: {
                Status vt_st = Status::INTERNAL_ERROR;
                hdcam::BufWriter w;
                Return<void> vret = prov->getVendorTags(
                    [&](Status st, const hidl_vec<android::hardware::camera::common::V1_0::VendorTagSection>& secs) {
                        vt_st = st;
                        w.u32(static_cast<uint32_t>(secs.size()));
                        for (size_t i = 0; i < secs.size(); i++) {
                            const auto& s = secs[i];
                            w.bytes(s.sectionName.c_str(), s.sectionName.size());
                            w.u32(static_cast<uint32_t>(s.tags.size()));
                            for (size_t j = 0; j < s.tags.size(); j++) {
                                const auto& t = s.tags[j];
                                w.u32(t.tagId);
                                w.bytes(t.tagName.c_str(), t.tagName.size());
                                w.u32(static_cast<uint32_t>(t.tagType));
                            }
                        }
                    });
                (void)vret.isOk();
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(vt_st), w.ptr(), w.size(), nullptr, 0);
                break;
            }

            case hdcam::CMD_GET_CHARS: {
                std::string name(reinterpret_cast<const char*>(req.data()), req.size());
                sp<ICameraDevice> dev = get_device_v3(prov, name);
                if (dev == nullptr) {
                    hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::ILLEGAL_ARGUMENT), nullptr, 0, nullptr, 0);
                    break;
                }
                Status c_st = Status::INTERNAL_ERROR;
                std::vector<uint8_t> blob;
                dev->getCameraCharacteristics([&](Status st, const CameraMetadata& meta) {
                    c_st = st;
                    if (st == Status::OK && meta.size() > 0) {
                        blob.assign(meta.data(), meta.data() + meta.size());
                    }
                });
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(c_st), blob.data(),
                                    static_cast<uint32_t>(blob.size()), nullptr, 0);
                break;
            }

            case hdcam::CMD_GET_RESOURCE_COST: {
                std::string name(reinterpret_cast<const char*>(req.data()), req.size());
                sp<ICameraDevice> dev = get_device_v3(prov, name);
                if (dev == nullptr) {
                    hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::ILLEGAL_ARGUMENT), nullptr, 0, nullptr, 0);
                    break;
                }
                Status r_st = Status::INTERNAL_ERROR;
                uint32_t cost = 100;
                dev->getResourceCost([&](Status st, const CameraResourceCost& rc) {
                    r_st = st;
                    cost = rc.resourceCost;
                });
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(r_st), &cost, sizeof(cost), nullptr, 0);
                break;
            }

            case hdcam::CMD_SET_TORCH: {
                if (req.size() < 2) {
                    hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::ILLEGAL_ARGUMENT), nullptr, 0, nullptr, 0);
                    break;
                }
                TorchMode mode = req[0] ? TorchMode::ON : TorchMode::OFF;
                std::string name(reinterpret_cast<const char*>(req.data() + 1), req.size() - 1);
                sp<ICameraDevice> dev = get_device_v3(prov, name);
                if (dev == nullptr) {
                    hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::ILLEGAL_ARGUMENT), nullptr, 0, nullptr, 0);
                    break;
                }
                Return<Status> ret = dev->setTorchMode(mode);
                Status st = ret.isOk() ? static_cast<Status>(ret) : Status::INTERNAL_ERROR;
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(st), nullptr, 0, nullptr, 0);
                break;
            }

            case hdcam::CMD_OPEN: {
                std::string name(reinterpret_cast<const char*>(req.data()), req.size());
                if (session != nullptr) {
                    clear_buffer_cache(buf_cache);
                    (void)session->close().isOk();
                    session = nullptr;
                }
                last_cfg_req.clear();
                last_cfg_resp.clear();
                req_count_logged = 0;
                // Reconnect if host provider restarted
                if (prov == nullptr || !prov->ping().isOk()) {
                    prov = connect_host_provider();
                }
                // Accept callback socket connection from non-root container proxy
                {
                    std::lock_guard<std::mutex> lk(g_cb_mu);
                    if (g_cb_fd >= 0) {
                        close(g_cb_fd);
                        g_cb_fd = -1;
                    }
                    struct timeval tv{2, 0};
                    setsockopt(cb_srv, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
                    int cbfd = accept(cb_srv, nullptr, nullptr);
                    if (cbfd >= 0) {
                        g_cb_fd = cbfd;
                    } else {
                        fprintf(stderr, "hybrisdroid-camera-host: cb accept failed: %s\n", strerror(errno));
                    }
                }
                sp<ICameraDevice> dev = get_device_v3(prov, name);
                if (dev == nullptr) {
                    hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::ILLEGAL_ARGUMENT), nullptr, 0, nullptr, 0);
                    break;
                }
                Status open_st = Status::INTERNAL_ERROR;
                Return<void> oret = dev->open(host_cb, [&](Status st, const sp<ICameraDeviceSession>& s) {
                    open_st = st;
                    if (st == Status::OK) session = s;
                });
                (void)oret.isOk();
                {
                    std::lock_guard<std::mutex> lk(g_mq_mu);
                    g_req_mq.reset();
                    g_res_mq.reset();
                    if (session != nullptr) {
                        Return<void> qr = session->getCaptureRequestMetadataQueue(
                            [&](const MQDescriptorSync<uint8_t>& desc) {
                                if (desc.isHandleValid()) {
                                    g_req_mq = std::make_unique<RequestMetadataQueue>(desc, true);
                                }
                            });
                        (void)qr.isOk();
                        Return<void> qres = session->getCaptureResultMetadataQueue(
                            [&](const MQDescriptorSync<uint8_t>& desc) {
                                if (desc.isHandleValid()) {
                                    g_res_mq = std::make_unique<RequestMetadataQueue>(desc, true);
                                }
                            });
                        (void)qres.isOk();
                    }
                }
                fprintf(stderr, "hybrisdroid-camera-host: open(%s) -> status=%u req_mq=%d res_mq=%d\n",
                        name.c_str(), static_cast<uint32_t>(open_st),
                        g_req_mq ? 1 : 0, g_res_mq ? 1 : 0);
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(open_st), nullptr, 0, nullptr, 0);
                break;
            }

            case hdcam::CMD_CONSTRUCT_DEFAULT_REQ: {
                if (!session || req.size() < 4) {
                    hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::CAMERA_DISCONNECTED), nullptr, 0, nullptr, 0);
                    break;
                }
                uint32_t tmpl = 0;
                memcpy(&tmpl, req.data(), 4);
                Status st_out = Status::INTERNAL_ERROR;
                std::vector<uint8_t> blob;
                session->constructDefaultRequestSettings(
                    static_cast<RequestTemplate>(tmpl),
                    [&](Status st, const CameraMetadata& meta) {
                        st_out = st;
                        if (st == Status::OK && meta.size() > 0) {
                            blob.assign(meta.data(), meta.data() + meta.size());
                        }
                    });
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(st_out), blob.data(),
                                    static_cast<uint32_t>(blob.size()), nullptr, 0);
                break;
            }

            case hdcam::CMD_CONFIGURE_STREAMS: {
                if (!session) {
                    hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::CAMERA_DISCONNECTED), nullptr, 0, nullptr, 0);
                    break;
                }
                // Fast-path: return cached HalStreamConfiguration when the exact same
                // stream config is resubmitted, avoiding 900ms CamX pipeline resets!
                if (!last_cfg_resp.empty() && req == last_cfg_req) {
                    hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::OK),
                                        last_cfg_resp.data(),
                                        static_cast<uint32_t>(last_cfg_resp.size()),
                                        nullptr, 0);
                    break;
                }
                hdcam::BufReader r(req.data(), req.size());
                uint32_t nstreams = r.u32();
                uint32_t opmode = r.u32();
                StreamConfiguration cfg{};
                cfg.operationMode = static_cast<StreamConfigurationMode>(opmode);
                cfg.streams.resize(nstreams);
                for (uint32_t i = 0; i < nstreams && r.ok(); i++) {
                    auto& s = cfg.streams[i];
                    s.id = r.i32();
                    s.streamType = static_cast<StreamType>(r.u32());
                    s.width = r.u32();
                    s.height = r.u32();
                    s.format = static_cast<PixelFormat>(r.u32());
                    s.usage = r.u64();
                    s.dataSpace = static_cast<int32_t>(r.u32());
                    s.rotation = static_cast<StreamRotation>(r.u32());
                }
                if (!r.ok()) {
                    hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::ILLEGAL_ARGUMENT), nullptr, 0, nullptr, 0);
                    break;
                }
                Status st_out = Status::INTERNAL_ERROR;
                hdcam::BufWriter w;
                clear_buffer_cache(buf_cache);
                Return<void> cret = session->configureStreams(
                    cfg, [&](Status st, const HalStreamConfiguration& hcfg) {
                        st_out = st;
                        w.u32(static_cast<uint32_t>(hcfg.streams.size()));
                        for (size_t i = 0; i < hcfg.streams.size(); i++) {
                            const auto& hs = hcfg.streams[i];
                            w.i32(hs.id);
                            w.u32(static_cast<uint32_t>(hs.overrideFormat));
                            w.u64(hs.producerUsage);
                            w.u64(hs.consumerUsage);
                            w.u32(hs.maxBuffers);
                        }
                    });
                (void)cret.isOk();
                if (st_out == Status::OK) {
                    last_cfg_req = req;
                    last_cfg_resp = w.buf();
                } else {
                    last_cfg_req.clear();
                    last_cfg_resp.clear();
                }
                fprintf(stderr, "hybrisdroid-camera-host: configureStreams(%u) -> status=%u\n",
                        nstreams, static_cast<uint32_t>(st_out));
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(st_out), w.ptr(), w.size(), nullptr, 0);
                break;
            }

            case hdcam::CMD_PROCESS_CAPTURE_REQ: {
                if (!session) {
                    close_fds(fds);
                    hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::CAMERA_DISCONNECTED), nullptr, 0, nullptr, 0);
                    break;
                }
                hdcam::BufReader r(req.data(), req.size());
                uint32_t nreq = r.u32();
                size_t fd_idx = 0;
                std::vector<native_handle_t*> alloc_handles;
                hidl_vec<CaptureRequest> creqs;
                creqs.resize(nreq);
                for (uint32_t i = 0; i < nreq && r.ok(); i++) {
                    auto& cr = creqs[i];
                    cr.frameNumber = r.u32();
                    cr.fmqSettingsSize = 0;
                    std::vector<uint8_t> settings;
                    r.read_bytes(&settings);
                    if (!settings.empty()) {
                        bool wrote_mq = false;
                        {
                            std::lock_guard<std::mutex> lk(g_mq_mu);
                            if (g_req_mq && g_req_mq->write(settings.data(), settings.size())) {
                                cr.fmqSettingsSize = static_cast<uint32_t>(settings.size());
                                wrote_mq = true;
                            }
                        }
                        if (!wrote_mq) {
                            cr.settings = settings;
                        }
                    }
                    uint32_t nbufs = r.u32();
                    cr.outputBuffers.resize(nbufs);
                    for (uint32_t j = 0; j < nbufs && r.ok(); j++) {
                        auto& b = cr.outputBuffers[j];
                        b.streamId = r.i32();
                        b.bufferId = r.u64();
                        b.status = static_cast<BufferStatus>(r.u32());
                        uint32_t bnfds = r.u32();
                        uint32_t bnints = r.u32();
                        std::vector<int32_t> ints(bnints);
                        for (uint32_t k = 0; k < bnints; k++) ints[k] = r.i32();
                        if (bnfds > 0 || bnints > 0) {
                            if (fd_idx + bnfds > fds.size()) { r = hdcam::BufReader(nullptr, 0); break; }
                            // Duplicate FDs into per-session cache keyed by (streamId, bufferId)
                            std::vector<int> dup_fds(bnfds, -1);
                            for (uint32_t k = 0; k < bnfds; k++) {
                                dup_fds[k] = dup(fds[fd_idx + k]);
                            }
                            fd_idx += bnfds;
                            native_handle_t* nh = make_native_handle(dup_fds, 0, bnfds, ints);
                            if (nh) {
                                uint64_t key = buf_key(b.streamId, b.bufferId);
                                auto it = buf_cache.find(key);
                                if (it != buf_cache.end() && it->second) {
                                    native_handle_close(it->second);
                                    native_handle_delete(it->second);
                                }
                                buf_cache[key] = nh;
                                b.buffer.setTo(nh, false);
                            }
                        } else if (b.bufferId != 0) {
                            auto it = buf_cache.find(buf_key(b.streamId, b.bufferId));
                            if (it != buf_cache.end() && it->second) {
                                b.buffer.setTo(it->second, false);
                            }
                        }
                        uint8_t has_acq = r.u8();
                        if (has_acq && fd_idx < fds.size()) {
                            std::vector<int32_t> empty;
                            native_handle_t* ah = make_native_handle(fds, fd_idx, 1, empty);
                            fd_idx += 1;
                            if (ah) {
                                alloc_handles.push_back(ah);
                                b.acquireFence.setTo(ah, false);
                            }
                        }
                    }
                }
                Status st_out = Status::INTERNAL_ERROR;
                uint32_t processed = 0;
                if (r.ok()) {
                    hidl_vec<android::hardware::camera::device::V3_2::BufferCache> empty_caches;
                    Return<void> pret = session->processCaptureRequest(
                        creqs, empty_caches,
                        [&](Status st, uint32_t num) {
                            st_out = st;
                            processed = num;
                        });
                    if (!pret.isOk()) {
                        fprintf(stderr, "hybrisdroid-camera-host: processCaptureRequest IPC failed: %s\n",
                                pret.description().c_str());
                        st_out = Status::CAMERA_DISCONNECTED;
                    } else if (req_count_logged < 3) {
                        req_count_logged++;
                        fprintf(stderr, "hybrisdroid-camera-host: processCaptureRequest #%u -> status=%u processed=%u\n",
                                req_count_logged, static_cast<uint32_t>(st_out), processed);
                    }
                }
                for (native_handle_t* nh : alloc_handles) native_handle_delete(nh);
                close_fds(fds);
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(st_out), &processed, sizeof(processed), nullptr, 0);
                break;
            }

            case hdcam::CMD_FLUSH: {
                Status st = Status::CAMERA_DISCONNECTED;
                if (session) {
                    Return<Status> ret = session->flush();
                    st = ret.isOk() ? static_cast<Status>(ret) : Status::INTERNAL_ERROR;
                }
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(st), nullptr, 0, nullptr, 0);
                break;
            }

            case hdcam::CMD_CLOSE: {
                if (session) {
                    clear_buffer_cache(buf_cache);
                    (void)session->close().isOk();
                    session = nullptr;
                }
                {
                    std::lock_guard<std::mutex> lk(g_mq_mu);
                    g_req_mq.reset();
                    g_res_mq.reset();
                }
                {
                    std::lock_guard<std::mutex> lk(g_cb_mu);
                    if (g_cb_fd >= 0) {
                        close(g_cb_fd);
                        g_cb_fd = -1;
                    }
                }
                fprintf(stderr, "hybrisdroid-camera-host: session closed (returned to Sailfish)\n");
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::OK), nullptr, 0, nullptr, 0);
                break;
            }

            default:
                close_fds(fds);
                hdcam::send_msg_fds(fd, static_cast<uint32_t>(Status::METHOD_NOT_SUPPORTED), nullptr, 0, nullptr, 0);
                break;
        }
        close_fds(fds);
    }

    if (session) {
        clear_buffer_cache(buf_cache);
        (void)session->close().isOk();
        session = nullptr;
    }
    std::lock_guard<std::mutex> lk(g_cb_mu);
    if (g_cb_fd >= 0) {
        close(g_cb_fd);
        g_cb_fd = -1;
    }
}

}  // namespace

int main(int argc, char** argv) {
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);

    if (argc >= 2 && strcmp(argv[1], "--probe") == 0) {
        return run_probe();
    }
    if (argc < 2) {
        fprintf(stderr, "Usage: %s --probe | <unix_socket_path>\n", argv[0]);
        return 2;
    }

    ::android::hardware::configureRpcThreadpool(4, false);
    sp<ICameraProvider> prov = connect_host_provider();
    if (prov == nullptr) {
        fprintf(stderr, "ERROR: host ICameraProvider/legacy/0 not found\n");
        return 1;
    }

    const char* sock_path = argv[1];
    std::string cb_sock_path = std::string(sock_path) + ".cb";
    int srv = bind_unix_server(sock_path);
    int cb_srv = bind_unix_server(cb_sock_path.c_str());
    if (srv < 0 || cb_srv < 0) {
        perror("bind_unix_server");
        return 1;
    }
    chmod(sock_path, 0666);
    chmod(cb_sock_path.c_str(), 0666);

    fprintf(stderr, "hybrisdroid-camera-host: listening on %s (cameras=%zu, cb=%s)\n",
            sock_path, get_camera_ids(prov).size(), cb_sock_path.c_str());
    while (g_running) {
        int cfd = accept(srv, nullptr, nullptr);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        handle_client(cfd, cb_srv, prov);
        close(cfd);
    }

    close(cb_srv);
    close(srv);
    unlink(cb_sock_path.c_str());
    unlink(sock_path);
    return 0;
}
