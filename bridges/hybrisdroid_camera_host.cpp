/*
 * HybrisDroid Host Camera2 Proxy Daemon — Step 1 (AppSupport-style)
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Connects directly to Sailfish OS's always-on host
 * android.hardware.camera.provider@2.4::ICameraProvider/legacy/0 over
 * /dev/hwbinder (ZERO provider stop/restart, ZERO /dev/video* exposure in
 * the container!) and exports camera enumeration & metadata over a private
 * Unix socket for the container-side ICameraProvider proxy.
 *
 * Usage:
 *   hybrisdroid-camera-host --probe              # enumerate host cameras & exit
 *   hybrisdroid-camera-host <unix_socket_path>   # serve proxy socket
 */

#define LOG_TAG "hybrisdroid-camera-host"

#include <android/hardware/camera/common/1.0/types.h>
#include <android/hardware/camera/device/3.2/ICameraDevice.h>
#include <android/hardware/camera/provider/2.4/ICameraProvider.h>
#include <hidl/HidlSupport.h>
#include <hidl/Status.h>
#include <log/log.h>

#include <errno.h>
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
#include <vector>

namespace {

using ::android::sp;
using ::android::hardware::hidl_string;
using ::android::hardware::hidl_vec;
using ::android::hardware::Return;
using ::android::hardware::camera::common::V1_0::CameraResourceCost;
using ::android::hardware::camera::common::V1_0::Status;
using ::android::hardware::camera::common::V1_0::TorchMode;
using ::android::hardware::camera::device::V3_2::CameraMetadata;
using ::android::hardware::camera::device::V3_2::ICameraDevice;
using ::android::hardware::camera::provider::V2_4::ICameraProvider;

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

static volatile sig_atomic_t g_running = 1;
static void on_sig(int) { g_running = 0; }

bool write_all(int fd, const void* buf, size_t len) {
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

bool read_all(int fd, void* buf, size_t len) {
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

bool send_reply(int fd, uint32_t status, const void* payload, uint32_t len) {
    MsgHdr h{status, len};
    if (!write_all(fd, &h, sizeof(h))) return false;
    if (len > 0 && !write_all(fd, payload, len)) return false;
    return true;
}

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

void handle_client(int fd, const sp<ICameraProvider>& prov) {
    while (g_running) {
        MsgHdr h{};
        if (!read_all(fd, &h, sizeof(h))) break;
        if (h.len > (4U * 1024U * 1024U)) break;

        std::vector<uint8_t> req(h.len);
        if (h.len > 0 && !read_all(fd, req.data(), h.len)) break;

        switch (h.op) {
            case CMD_PING: {
                send_reply(fd, static_cast<uint32_t>(Status::OK), nullptr, 0);
                break;
            }
            case CMD_LIST_CAMERAS: {
                auto ids = get_camera_ids(prov);
                std::vector<uint8_t> out;
                uint32_t count = static_cast<uint32_t>(ids.size());
                out.resize(sizeof(uint32_t));
                memcpy(out.data(), &count, sizeof(uint32_t));
                for (const auto& id : ids) {
                    uint32_t slen = static_cast<uint32_t>(id.size());
                    size_t off = out.size();
                    out.resize(off + sizeof(uint32_t) + slen);
                    memcpy(out.data() + off, &slen, sizeof(uint32_t));
                    memcpy(out.data() + off + sizeof(uint32_t), id.data(), slen);
                }
                send_reply(fd, static_cast<uint32_t>(Status::OK), out.data(),
                           static_cast<uint32_t>(out.size()));
                break;
            }
            case CMD_GET_CHARS: {
                std::string name(reinterpret_cast<const char*>(req.data()), req.size());
                sp<ICameraDevice> dev = get_device_v3(prov, name);
                if (dev == nullptr) {
                    send_reply(fd, static_cast<uint32_t>(Status::ILLEGAL_ARGUMENT), nullptr, 0);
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
                send_reply(fd, static_cast<uint32_t>(c_st), blob.data(),
                           static_cast<uint32_t>(blob.size()));
                break;
            }
            case CMD_GET_RESOURCE_COST: {
                std::string name(reinterpret_cast<const char*>(req.data()), req.size());
                sp<ICameraDevice> dev = get_device_v3(prov, name);
                if (dev == nullptr) {
                    send_reply(fd, static_cast<uint32_t>(Status::ILLEGAL_ARGUMENT), nullptr, 0);
                    break;
                }
                Status r_st = Status::INTERNAL_ERROR;
                uint32_t cost = 100;
                dev->getResourceCost([&](Status st, const CameraResourceCost& rc) {
                    r_st = st;
                    cost = rc.resourceCost;
                });
                send_reply(fd, static_cast<uint32_t>(r_st), &cost, sizeof(cost));
                break;
            }
            case CMD_SET_TORCH: {
                if (req.size() < 2) {
                    send_reply(fd, static_cast<uint32_t>(Status::ILLEGAL_ARGUMENT), nullptr, 0);
                    break;
                }
                TorchMode mode = req[0] ? TorchMode::ON : TorchMode::OFF;
                std::string name(reinterpret_cast<const char*>(req.data() + 1), req.size() - 1);
                sp<ICameraDevice> dev = get_device_v3(prov, name);
                if (dev == nullptr) {
                    send_reply(fd, static_cast<uint32_t>(Status::ILLEGAL_ARGUMENT), nullptr, 0);
                    break;
                }
                Return<Status> ret = dev->setTorchMode(mode);
                Status st = ret.isOk() ? static_cast<Status>(ret) : Status::INTERNAL_ERROR;
                send_reply(fd, static_cast<uint32_t>(st), nullptr, 0);
                break;
            }
            default:
                send_reply(fd, static_cast<uint32_t>(Status::METHOD_NOT_SUPPORTED), nullptr, 0);
                break;
        }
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

    sp<ICameraProvider> prov = connect_host_provider();
    if (prov == nullptr) {
        fprintf(stderr, "ERROR: host ICameraProvider/legacy/0 not found\n");
        return 1;
    }

    const char* sock_path = argv[1];
    unlink(sock_path);
    int srv = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (srv < 0) {
        perror("socket");
        return 1;
    }
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, sock_path, sizeof(addr.sun_path) - 1);
    if (bind(srv, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        perror("bind");
        close(srv);
        return 1;
    }
    chmod(sock_path, 0660);
    if (listen(srv, 4) != 0) {
        perror("listen");
        close(srv);
        return 1;
    }

    fprintf(stderr, "hybrisdroid-camera-host: listening on %s (cameras=%zu)\n",
            sock_path, get_camera_ids(prov).size());
    while (g_running) {
        int cfd = accept(srv, nullptr, nullptr);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        handle_client(cfd, prov);
        close(cfd);
    }

    close(srv);
    unlink(sock_path);
    return 0;
}
