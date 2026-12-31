/*
 * HybrisDroid Minimal Zero-Dependency Wayland Wire Client (Chapter 4)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Speaks the exact Wayland wire protocol directly over AF_UNIX + SCM_RIGHTS
 * without needing libffi, libexpat, or libwayland-client.
 *
 * Supports:
 *  - wl_display, wl_registry, wl_compositor, wl_surface, wl_buffer
 *  - xdg_wm_base, xdg_surface, xdg_toplevel (standard Wayland shell)
 *  - android_wlegl v2 + android_wlegl_handle (zero-copy Qualcomm gralloc buffers)
 *  - wl_seat + wl_touch (event callbacks for Chapter 4 InputFlinger bridging)
 */

#pragma once

#include <cstdint>
#include <cstring>
#include <errno.h>
#include <fcntl.h>
#include <functional>
#include <log/log.h>
#include <map>
#include <mutex>
#include <poll.h>
#include <set>
#include <string>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace hybrisdroid::wl {

struct TouchEvent {
    enum Type { DOWN, UP, MOTION, FRAME, CANCEL } type;
    int32_t id = 0;
    uint32_t time_ms = 0;
    float x = 0.0f;
    float y = 0.0f;
};

class Client {
   public:
    ~Client() { disconnect(); }

    bool connect(const char* socket_path) {
        std::lock_guard<std::mutex> lock(mSendMu);
        if (mFd >= 0) return true;

        int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) {
            ALOGE("wl_wire: socket() failed: %s", strerror(errno));
            return false;
        }
        struct sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        if (strlen(socket_path) >= sizeof(addr.sun_path)) {
            ALOGE("wl_wire: socket path too long: %s", socket_path);
            ::close(fd);
            return false;
        }
        strncpy(addr.sun_path, socket_path, sizeof(addr.sun_path) - 1);
        if (::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
            ALOGE("wl_wire: connect(%s) failed: %s", socket_path, strerror(errno));
            ::close(fd);
            return false;
        }
        mFd = fd;
        mNextId = 2;

        // wl_display.get_registry (obj 1, op 1, new_id)
        mRegistryId = allocIdLocked();
        sendMsgLocked(1, 1, {mRegistryId});

        // wl_display.sync (obj 1, op 0, new_id)
        uint32_t sync_id = allocIdLocked();
        mSyncDone = false;
        sendMsgLocked(1, 0, {sync_id});
        mSendMu.unlock();
        waitUntil([this]() { return mSyncDone || mFd < 0; }, 3000);
        mSendMu.lock();

        if (!mCompositorId || !mAndroidWleglId || (!mWlShellId && !mXdgWmBaseId)) {
            ALOGE("wl_wire: missing globals compositor=%u wlegl=%u wl_shell=%u xdg=%u",
                  mCompositorId, mAndroidWleglId, mWlShellId, mXdgWmBaseId);
            return false;
        }

        // Bind required globals
        mBoundCompositor = bindGlobalLocked(mCompositorId, "wl_compositor",
                                            mCompositorVer < 3 ? mCompositorVer : 3);
        mBoundWlegl = bindGlobalLocked(mAndroidWleglId, "android_wlegl",
                                       mWleglVer < 2 ? mWleglVer : 2);
        if (mShmId) {
            mBoundShm = bindGlobalLocked(mShmId, "wl_shm", 1);
        }
        if (mQtSurfExtId) {
            mBoundQtSurfExt = bindGlobalLocked(mQtSurfExtId, "qt_surface_extension", 1);
        }
        if (mSeatId) {
            mBoundSeat = bindGlobalLocked(mSeatId, "wl_seat", mSeatVer < 3 ? mSeatVer : 3);
            if (mBoundSeat) {
                mTouchId = allocIdLocked();
                sendMsgLocked(mBoundSeat, 2 /* get_touch */, {mTouchId});
                if (mDataDevMgrId) {
                    mBoundDataDevMgr = bindGlobalLocked(mDataDevMgrId, "wl_data_device_manager", 1);
                    mDataDeviceId = allocIdLocked();
                    sendMsgLocked(mBoundDataDevMgr, 1 /* get_data_device */, {mDataDeviceId, mBoundSeat});
                    ALOGI("wl_wire: bound wl_data_device id=%u (Sailfish->Android clipboard)", mDataDeviceId);
                }
            }
        }

        // Prefer wl_shell v1 on Sailfish Lipstick (silent headless boot: bind wl_shell now,
        // create the first wl_surface lazily inside ensureWindow() only when an app opens).
        if (mWlShellId) {
            mBoundWlShell = bindGlobalLocked(mWlShellId, "wl_shell", 1);
            mConfigured = true;
        } else {
            mSurfaceId = allocIdLocked();
            sendMsgLocked(mBoundCompositor, 0 /* create_surface */, {mSurfaceId});
            mBoundXdg = bindGlobalLocked(mXdgWmBaseId, "xdg_wm_base",
                                         mXdgVer < 3 ? mXdgVer : 3);
            mXdgSurfaceId = allocIdLocked();
            sendMsgLocked(mBoundXdg, 2 /* get_xdg_surface */, {mXdgSurfaceId, mSurfaceId});
            mXdgToplevelId = allocIdLocked();
            sendMsgLocked(mXdgSurfaceId, 1 /* get_toplevel */, {mXdgToplevelId});
            sendStringLocked(mXdgToplevelId, 2 /* set_title */, "HybrisDroid");
            sendStringLocked(mXdgToplevelId, 3 /* set_app_id */, "org.hybrisdroid.runtime");
            sendMsgLocked(mXdgToplevelId, 11 /* set_fullscreen */, {0});
            sendMsgLocked(mSurfaceId, 6 /* commit */, {});
        }

        uint32_t sync2 = allocIdLocked();
        mSyncDone = false;
        sendMsgLocked(1, 0, {sync2});
        mSendMu.unlock();
        waitUntil([this]() { return mSyncDone || mFd < 0; }, 3000);
        mSendMu.lock();

        ALOGI("wl_wire: connected to %s (surface=%u wlegl=%u xdg=%u configured=%d)",
              socket_path, mSurfaceId, mBoundWlegl, mBoundXdg, mConfigured ? 1 : 0);
        return mFd >= 0;
    }

    void disconnect() {
        std::lock_guard<std::mutex> lock(mSendMu);
        if (mFd >= 0) {
            ::close(mFd);
            mFd = -1;
        }
    }

    bool isConnected() const { return mFd >= 0; }

    // Create (if needed) and activate a dedicated wl_shell window for an Android app package.
    // Returns the active wl_surface id so subsequent attachAndCommit() frames target this card.
    uint32_t ensureWindow(const std::string& app_id, const std::string& title) {
        std::lock_guard<std::mutex> lock(mSendMu);
        if (mFd < 0 || !mBoundCompositor || !mBoundWlShell) return mSurfaceId;
        auto it = mWindows.find(app_id);
        if (it != mWindows.end()) {
            mActiveSurfaceId = it->second.surface_id;
            mActiveAppId = app_id;
            return mActiveSurfaceId;
        }
        // Reuse the initial boot surface for the very first real app so no blank orphan card remains.
        if (mWindows.empty() && mSurfaceId && mShellSurfaceId) {
            sendStringLocked(mShellSurfaceId, 8 /* set_title */, (title.empty() ? app_id : title).c_str());
            sendStringLocked(mShellSurfaceId, 9 /* set_class */, app_id.c_str());
            uint32_t ext_surf = attachExtendedSurfaceLocked(mSurfaceId, app_id);
            mWindows[app_id] = Window{mSurfaceId, mShellSurfaceId, ext_surf};
            mSurfToApp[mSurfaceId] = app_id;
            mActiveSurfaceId = mSurfaceId;
            mActiveAppId = app_id;
            ALOGI("wl_wire: claimed initial window app=%s surface=%u ext=%u title=%s",
                  app_id.c_str(), mSurfaceId, ext_surf, title.c_str());
            return mSurfaceId;
        }
        uint32_t surf = allocIdLocked();
        sendMsgLocked(mBoundCompositor, 0 /* create_surface */, {surf});
        uint32_t shell_surf = allocIdLocked();
        sendMsgLocked(mBoundWlShell, 0 /* get_shell_surface */, {shell_surf, surf});
        sendStringLocked(shell_surf, 8 /* set_title */, (title.empty() ? app_id : title).c_str());
        sendStringLocked(shell_surf, 9 /* set_class */, app_id.c_str());
        sendMsgLocked(shell_surf, 5 /* set_fullscreen */, {0, 0, 0});
        uint32_t ext_surf = attachExtendedSurfaceLocked(surf, app_id);
        sendMsgLocked(surf, 6 /* commit */, {});
        mShellSurfaceIds.insert(shell_surf);
        mWindows[app_id] = Window{surf, shell_surf, ext_surf};
        mSurfToApp[surf] = app_id;
        mActiveSurfaceId = surf;
        mActiveAppId = app_id;
        ALOGI("wl_wire: created per-app window app=%s surface=%u shell=%u ext=%u title=%s (total=%zu)",
              app_id.c_str(), surf, shell_surf, ext_surf, title.c_str(), mWindows.size());
        return surf;
    }

    // Force Sailfish Lipstick to raise an app card to the foreground by recreating its
    // wl_shell_surface (wl_shell v1 has no activate/raise request). Zero duplicate cards.
    bool isFrozen() {
        std::lock_guard<std::mutex> lock(mSendMu);
        return mFrozen;
    }

    bool hasActiveSurface() {
        std::lock_guard<std::mutex> lock(mSendMu);
        return (mActiveSurfaceId ? mActiveSurfaceId : mSurfaceId) != 0;
    }

    void setFrozen(bool frozen) {
        std::lock_guard<std::mutex> lock(mSendMu);
        mFrozen = frozen;
    }

    bool activateExistingWindow(const std::string& app_id) {
        std::lock_guard<std::mutex> lock(mSendMu);
        auto it = mWindows.find(app_id);
        if (it == mWindows.end()) return false;
        mActiveSurfaceId = it->second.surface_id;
        mActiveAppId = app_id;
        mFrozen = false;
        return true;
    }

    uint32_t raiseWindow(const std::string& app_id, const std::string& title) {
        closeWindow(app_id);
        uint32_t s = ensureWindow(app_id, title);
        std::lock_guard<std::mutex> lock(mSendMu);
        mFrozen = false;
        return s;
    }

    // Drop a window mapping without sending wl_surface.destroy (safe when Lipstick
    // already tore down the surface via qt_extended_surface.close).
    void forgetWindow(const std::string& app_id) {
        std::lock_guard<std::mutex> lock(mSendMu);
        auto it = mWindows.find(app_id);
        if (it == mWindows.end()) return;
        uint32_t surf = it->second.surface_id;
        uint32_t ext_surf = it->second.ext_surface_id;
        // Keep shell_surface_id in mShellSurfaceIds so we keep replying pong()
        // if Sailfish Lipstick sends a lingering wl_shell_surface.ping() while
        // tearing down the closed card (prevents "is not responding" dialogs).
        if (ext_surf) {
            mExtSurfaceIds.erase(ext_surf);
            mExtSurfToApp.erase(ext_surf);
        }
        mWindows.erase(it);
        mSurfToApp.erase(surf);
        if (surf == mSurfaceId) {
            mSurfaceId = 0;
            mShellSurfaceId = 0;
        }
        if (mActiveSurfaceId == surf) {
            mActiveAppId.clear();
            mActiveSurfaceId = 0;
        }
        ALOGI("wl_wire: forgot closed window app=%s (remaining=%zu)", app_id.c_str(), mWindows.size());
    }

    void closeWindow(const std::string& app_id) {
        std::lock_guard<std::mutex> lock(mSendMu);
        auto it = mWindows.find(app_id);
        if (it == mWindows.end()) return;
        uint32_t surf = it->second.surface_id;
        uint32_t ext_surf = it->second.ext_surface_id;
        // Keep shell_surface_id in mShellSurfaceIds so we keep replying pong()
        // if Sailfish Lipstick sends a lingering wl_shell_surface.ping() while
        // tearing down the closed card (prevents "is not responding" dialogs).
        if (ext_surf) {
            mExtSurfaceIds.erase(ext_surf);
            mExtSurfToApp.erase(ext_surf);
        }
        mWindows.erase(it);
        if (mFd >= 0) {
            // wl_surface.destroy is op 0; wl_shell_surface has no destroy in v1.
            sendMsgLocked(surf, 0 /* destroy */, {});
        }
        if (surf == mSurfaceId) {
            mSurfaceId = 0;
            mShellSurfaceId = 0;
        }
        if (mActiveSurfaceId == surf) {
            if (!mWindows.empty()) {
                mActiveAppId = mWindows.begin()->first;
                mActiveSurfaceId = mWindows.begin()->second.surface_id;
            } else {
                mActiveAppId.clear();
                mActiveSurfaceId = 0;
            }
        }
        ALOGI("wl_wire: closed window app=%s (remaining=%zu)", app_id.c_str(), mWindows.size());
    }

    // Attach a private wl_shm XRGB8888 snapshot (from Android raw screencap) to an
    // inactive app card so SurfaceFlinger recycling its zero-copy gralloc BufferQueue
    // can never overwrite the inactive card's pixels on Sailfish Lipstick.
    bool attachShmSnapshot(const std::string& app_id, const char* raw_path) {
        int rfd = ::open(raw_path, O_RDONLY | O_CLOEXEC);
        if (rfd < 0) {
            ALOGE("wl_wire: snapshot open %s failed: %s", raw_path, strerror(errno));
            return false;
        }
        struct stat st{};
        if (::fstat(rfd, &st) != 0 || st.st_size < 16) {
            ::close(rfd);
            return false;
        }
        uint32_t hdr[4] = {0, 0, 0, 0};
        if (::read(rfd, hdr, sizeof(hdr)) != sizeof(hdr)) {
            ::close(rfd);
            return false;
        }
        uint32_t w = hdr[0], h = hdr[1];
        if (w == 0 || h == 0 || w > 4096 || h > 4096) {
            ::close(rfd);
            return false;
        }
        size_t px_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
        off_t px_off = (static_cast<size_t>(st.st_size) >= px_bytes + 16) ? 16 : 12;
        if (static_cast<size_t>(st.st_size) < px_bytes + static_cast<size_t>(px_off)) {
            ::close(rfd);
            return false;
        }
        if (::lseek(rfd, px_off, SEEK_SET) != px_off) {
            ::close(rfd);
            return false;
        }

        char tmpl[] = "/dev/shm/hybrisdroid_snap_XXXXXX";
        int sfd = ::mkstemp(tmpl);
        if (sfd < 0) {
            char tmpl2[] = "/data/local/tmp/hybrisdroid_shm_XXXXXX";
            sfd = ::mkstemp(tmpl2);
            if (sfd < 0) { ::close(rfd); return false; }
            ::unlink(tmpl2);
        } else {
            ::unlink(tmpl);
        }
        if (::ftruncate(sfd, static_cast<off_t>(px_bytes)) != 0) {
            ::close(sfd);
            ::close(rfd);
            return false;
        }
        uint8_t* dst = static_cast<uint8_t*>(
            ::mmap(nullptr, px_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0));
        if (dst == MAP_FAILED) {
            ::close(sfd);
            ::close(rfd);
            return false;
        }
        // Read RGBA_8888 directly and swap R<->B in-place to XRGB8888
        size_t total = 0;
        while (total < px_bytes) {
            ssize_t n = ::read(rfd, dst + total, px_bytes - total);
            if (n <= 0) break;
            total += static_cast<size_t>(n);
        }
        ::close(rfd);
        for (size_t i = 0; i + 3 < px_bytes; i += 4) {
            uint8_t r = dst[i];
            dst[i] = dst[i + 2];
            dst[i + 2] = r;
            dst[i + 3] = 0xFF;
        }
        ::munmap(dst, px_bytes);

        std::lock_guard<std::mutex> lock(mSendMu);
        if (mFd < 0 || !mBoundShm) {
            ::close(sfd);
            return false;
        }
        auto it = mWindows.find(app_id);
        if (it == mWindows.end()) {
            ::close(sfd);
            return false;
        }
        uint32_t surf = it->second.surface_id;
        uint32_t pool_id = allocIdLocked();
        if (!sendMsgWithFdLocked(mBoundShm, 0 /* create_pool */,
                                 {pool_id, static_cast<uint32_t>(px_bytes)}, sfd)) {
            ::close(sfd);
            return false;
        }
        ::close(sfd);

        uint32_t buf_id = allocIdLocked();
        sendMsgLocked(pool_id, 0 /* create_buffer */,
                      {buf_id, 0 /* offset */, w, h, w * 4 /* stride */, 1 /* XRGB8888 */});
        sendMsgLocked(pool_id, 1 /* destroy */, {});

        trackBuffer(buf_id);
        sendMsgLocked(surf, 1 /* attach */, {buf_id, 0, 0});
        sendMsgLocked(surf, 2 /* damage */, {0, 0, w, h});
        sendMsgLocked(surf, 6 /* commit */, {});
        ALOGI("wl_wire: attached private wl_shm snapshot to app=%s surface=%u (%ux%u buf=%u)",
              app_id.c_str(), surf, w, h, buf_id);
        return true;
    }

    std::string activeAppId() {
        std::lock_guard<std::mutex> lock(mSendMu);
        return mActiveAppId;
    }

    // Create a zero-copy wl_buffer from a Qualcomm Android native_handle_t.
    // Caller keeps ownership of the FDs inside handle (we dup internally only during send).
    uint32_t createAndroidBuffer(const int* fds, int num_fds,
                                 const int32_t* ints, int num_ints,
                                 int32_t width, int32_t height,
                                 int32_t stride, int32_t format, int32_t usage) {
        std::lock_guard<std::mutex> lock(mSendMu);
        if (mFd < 0 || !mBoundWlegl || num_fds <= 0 || num_ints < 0) return 0;

        // android_wlegl.create_handle(id, num_fds, ints_array)
        uint32_t handle_id = allocIdLocked();
        std::vector<uint32_t> payload;
        payload.push_back(handle_id);
        payload.push_back(static_cast<uint32_t>(num_fds));
        uint32_t byte_len = static_cast<uint32_t>(num_ints) * 4;
        payload.push_back(byte_len);
        for (int i = 0; i < num_ints; ++i) {
            payload.push_back(static_cast<uint32_t>(ints[i]));
        }
        if (!sendMsgLocked(mBoundWlegl, 0 /* create_handle */, payload)) return 0;

        // android_wlegl_handle.add_fd(fd) for each FD via SCM_RIGHTS
        for (int i = 0; i < num_fds; ++i) {
            if (fds[i] < 0) return 0;
            if (!sendMsgWithFdLocked(handle_id, 0 /* add_fd */, {}, fds[i])) return 0;
        }

        // android_wlegl.create_buffer(id, width, height, stride, format, usage, native_handle)
        uint32_t buf_id = allocIdLocked();
        if (!sendMsgLocked(mBoundWlegl, 1 /* create_buffer */,
                           {buf_id,
                            static_cast<uint32_t>(width),
                            static_cast<uint32_t>(height),
                            static_cast<uint32_t>(stride),
                            static_cast<uint32_t>(format),
                            static_cast<uint32_t>(usage),
                            handle_id})) {
            return 0;
        }

        // android_wlegl_handle.destroy() immediately per protocol spec
        sendMsgLocked(handle_id, 1 /* destroy */, {});
        return buf_id;
    }

    void destroyBuffer(uint32_t buf_id) {
        std::lock_guard<std::mutex> lock(mSendMu);
        if (mFd >= 0 && buf_id) {
            sendMsgLocked(buf_id, 0 /* wl_buffer.destroy */, {});
        }
    }

    bool attachAndCommit(uint32_t buf_id, int32_t width, int32_t height) {
        std::lock_guard<std::mutex> lock(mSendMu);
        if (mFrozen) return false;
        uint32_t target = mActiveSurfaceId ? mActiveSurfaceId : mSurfaceId;
        if (mFd < 0 || !target || !buf_id) return false;
        // wl_surface.attach(buffer, x=0, y=0)
        if (!sendMsgLocked(target, 1, {buf_id, 0, 0})) return false;
        // wl_surface.damage(x=0, y=0, width, height)
        if (!sendMsgLocked(target, 2,
                           {0, 0, static_cast<uint32_t>(width), static_cast<uint32_t>(height)})) {
            return false;
        }
        // wl_surface.commit()
        return sendMsgLocked(target, 6, {});
    }

    void dispatch(int timeout_ms) {
        if (mFd < 0) return;
        struct pollfd pfd{mFd, POLLIN, 0};
        int pr = ::poll(&pfd, 1, timeout_ms);
        if (pr <= 0 || !(pfd.revents & POLLIN)) return;

        uint8_t tmp[8192];
        ssize_t n = ::recv(mFd, tmp, sizeof(tmp), MSG_DONTWAIT);
        if (n <= 0) {
            if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
                ALOGE("wl_wire: connection closed/error: %s", strerror(errno));
                std::lock_guard<std::mutex> lock(mSendMu);
                ::close(mFd);
                mFd = -1;
            }
            return;
        }
        mInBuf.insert(mInBuf.end(), tmp, tmp + n);
        parseIncoming();
    }

    void setBufferReleaseCallback(std::function<void(uint32_t)> cb) { mOnBufferRelease = std::move(cb); }
    void setTouchCallback(std::function<void(const TouchEvent&)> cb) { mOnTouch = std::move(cb); }
    void setWindowCloseCallback(std::function<void(const std::string&)> cb) { mOnWindowClose = std::move(cb); }
    void setWindowFocusCallback(std::function<void(const std::string&)> cb) { mOnWindowFocus = std::move(cb); }

   private:
    uint32_t attachExtendedSurfaceLocked(uint32_t surf_id, const std::string& app_id) {
        if (!mBoundQtSurfExt || !surf_id) return 0;
        uint32_t ext_id = allocIdLocked();
        sendMsgLocked(mBoundQtSurfExt, 0 /* get_extended_surface */, {ext_id, surf_id});
        mExtSurfaceIds.insert(ext_id);
        mExtSurfToApp[ext_id] = app_id;
        return ext_id;
    }
    uint32_t allocIdLocked() { return mNextId++; }

    bool sendMsgLocked(uint32_t obj_id, uint16_t op, const std::vector<uint32_t>& words) {
        if (mFd < 0) return false;
        uint16_t size = static_cast<uint16_t>(8 + words.size() * 4);
        std::vector<uint32_t> pkt(2 + words.size());
        pkt[0] = obj_id;
        pkt[1] = (static_cast<uint32_t>(size) << 16) | op;
        for (size_t i = 0; i < words.size(); ++i) pkt[2 + i] = words[i];
        const uint8_t* ptr = reinterpret_cast<const uint8_t*>(pkt.data());
        size_t rem = size;
        while (rem > 0) {
            ssize_t w = ::send(mFd, ptr, rem, MSG_NOSIGNAL);
            if (w <= 0) {
                if (errno == EINTR) continue;
                ALOGE("wl_wire: send() failed: %s", strerror(errno));
                return false;
            }
            ptr += w;
            rem -= static_cast<size_t>(w);
        }
        return true;
    }

    bool sendMsgWithFdLocked(uint32_t obj_id, uint16_t op, const std::vector<uint32_t>& words, int fd) {
        if (mFd < 0) return false;
        uint16_t size = static_cast<uint16_t>(8 + words.size() * 4);
        std::vector<uint32_t> pkt(2 + words.size());
        pkt[0] = obj_id;
        pkt[1] = (static_cast<uint32_t>(size) << 16) | op;
        for (size_t i = 0; i < words.size(); ++i) pkt[2 + i] = words[i];

        struct iovec iov{pkt.data(), size};
        union {
            char buf[CMSG_SPACE(sizeof(int))];
            struct cmsghdr align;
        } u{};
        struct msghdr msg{};
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        msg.msg_control = u.buf;
        msg.msg_controllen = sizeof(u.buf);
        struct cmsghdr* cmsg = CMSG_FIRSTHDR(&msg);
        cmsg->cmsg_level = SOL_SOCKET;
        cmsg->cmsg_type = SCM_RIGHTS;
        cmsg->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(cmsg), &fd, sizeof(int));

        ssize_t w;
        do {
            w = ::sendmsg(mFd, &msg, MSG_NOSIGNAL);
        } while (w < 0 && errno == EINTR);
        if (w < 0) {
            ALOGE("wl_wire: sendmsg(SCM_RIGHTS) failed: %s", strerror(errno));
            return false;
        }
        return true;
    }

    bool sendStringLocked(uint32_t obj_id, uint16_t op, const char* str) {
        uint32_t slen = static_cast<uint32_t>(strlen(str) + 1);
        uint32_t padded = (slen + 3) & ~3u;
        std::vector<uint32_t> words(1 + padded / 4, 0);
        words[0] = slen;
        memcpy(&words[1], str, slen);
        return sendMsgLocked(obj_id, op, words);
    }

    uint32_t bindGlobalLocked(uint32_t name, const char* iface, uint32_t version) {
        uint32_t new_id = allocIdLocked();
        uint32_t slen = static_cast<uint32_t>(strlen(iface) + 1);
        uint32_t padded = (slen + 3) & ~3u;
        std::vector<uint32_t> words;
        words.push_back(name);
        words.push_back(slen);
        size_t base = words.size();
        words.resize(base + padded / 4, 0);
        memcpy(&words[base], iface, slen);
        words.push_back(version);
        words.push_back(new_id);
        sendMsgLocked(mRegistryId, 0 /* bind */, words);
        return new_id;
    }

    void waitUntil(const std::function<bool()>& pred, int max_ms) {
        int elapsed = 0;
        while (!pred() && elapsed < max_ms) {
            dispatch(50);
            elapsed += 50;
        }
    }

    void parseIncoming() {
        size_t off = 0;
        while (off + 8 <= mInBuf.size()) {
            uint32_t oid, size_op;
            memcpy(&oid, mInBuf.data() + off, 4);
            memcpy(&size_op, mInBuf.data() + off + 4, 4);
            uint16_t size = static_cast<uint16_t>(size_op >> 16);
            uint16_t op = static_cast<uint16_t>(size_op & 0xffff);
            if (size < 8 || off + size > mInBuf.size()) break;
            const uint8_t* p = mInBuf.data() + off + 8;
            size_t plen = size - 8;
            handleEvent(oid, op, p, plen);
            off += size;
        }
        if (off > 0) mInBuf.erase(mInBuf.begin(), mInBuf.begin() + static_cast<ptrdiff_t>(off));
    }

    void handleEvent(uint32_t oid, uint16_t op, const uint8_t* p, size_t plen) {
        if (oid == 1 && op == 0 && plen >= 12) {
            uint32_t target_id = 0, code = 0, slen = 0;
            memcpy(&target_id, p, 4);
            memcpy(&code, p + 4, 4);
            memcpy(&slen, p + 8, 4);
            std::string msg;
            if (slen > 0 && 12 + slen <= plen) msg.assign(reinterpret_cast<const char*>(p + 12), slen - 1);
            ALOGE("wl_display.error obj=%u code=%u msg=%s", target_id, code, msg.c_str());
        } else if (oid == mRegistryId && op == 0 && plen >= 12) {
            uint32_t name = 0, slen = 0;
            memcpy(&name, p, 4);
            memcpy(&slen, p + 4, 4);
            uint32_t padded = (slen + 3) & ~3u;
            if (8 + padded + 4 <= plen) {
                std::string iface(reinterpret_cast<const char*>(p + 8), slen > 0 ? slen - 1 : 0);
                uint32_t ver = 0;
                memcpy(&ver, p + 8 + padded, 4);
                if (iface == "wl_compositor") { mCompositorId = name; mCompositorVer = ver; }
                else if (iface == "android_wlegl") { mAndroidWleglId = name; mWleglVer = ver; }
                else if (iface == "wl_shm") { mShmId = name; }
                else if (iface == "qt_surface_extension") { mQtSurfExtId = name; }
                else if (iface == "wl_shell") { mWlShellId = name; }
                else if (iface == "xdg_wm_base") { mXdgWmBaseId = name; mXdgVer = ver; }
                else if (iface == "wl_seat") { mSeatId = name; mSeatVer = ver; }
                else if (iface == "wl_data_device_manager") { mDataDevMgrId = name; }
            }
        } else if (mExtSurfaceIds.count(oid)) {
            if (op == 0 /* qt_extended_surface.onscreen_visibility */ && plen >= 4) {
                int32_t vis = 0;
                memcpy(&vis, p, 4);
                std::string ext_app;
                std::string focused_app;
                uint32_t target_surf = 0;
                {
                    std::lock_guard<std::mutex> lock(mSendMu);
                    auto it = mExtSurfToApp.find(oid);
                    if (it != mExtSurfToApp.end()) {
                        ext_app = it->second;
                        if (vis == 1) {
                            auto wit = mWindows.find(it->second);
                            if (wit != mWindows.end() && wit->second.surface_id != mActiveSurfaceId) {
                                target_surf = wit->second.surface_id;
                                focused_app = it->second;
                            }
                        }
                    }
                }
                ALOGI("wl_wire: onscreen_visibility=%d app=%s ext=%u", vis, ext_app.c_str(), oid);
                if (!focused_app.empty()) {
                    ALOGI("wl_wire: onscreen_visibility=1 requesting switch -> app=%s surf=%u",
                          focused_app.c_str(), target_surf);
                    if (mOnWindowFocus) mOnWindowFocus(focused_app);
                }
            } else if (op == 2 /* qt_extended_surface.close */) {
                std::string app_id;
                {
                    std::lock_guard<std::mutex> lock(mSendMu);
                    auto it = mExtSurfToApp.find(oid);
                    if (it != mExtSurfToApp.end()) app_id = it->second;
                }
                if (!app_id.empty()) {
                    ALOGI("wl_wire: qt_extended_surface.close app=%s ext=%u", app_id.c_str(), oid);
                    if (mOnWindowClose) mOnWindowClose(app_id);
                }
            }
        } else if (mShellSurfaceIds.count(oid) && op == 0 /* ping */ && plen >= 4) {
            uint32_t serial = 0;
            memcpy(&serial, p, 4);
            std::lock_guard<std::mutex> lock(mSendMu);
            sendMsgLocked(oid, 0 /* pong */, {serial});
        } else if (oid == mBoundXdg && op == 0 /* ping */ && plen >= 4) {
            uint32_t serial = 0;
            memcpy(&serial, p, 4);
            std::lock_guard<std::mutex> lock(mSendMu);
            sendMsgLocked(mBoundXdg, 3 /* pong */, {serial});
        } else if (oid == mXdgSurfaceId && op == 0 /* configure */ && plen >= 4) {
            uint32_t serial = 0;
            memcpy(&serial, p, 4);
            {
                std::lock_guard<std::mutex> lock(mSendMu);
                sendMsgLocked(mXdgSurfaceId, 4 /* ack_configure */, {serial});
            }
            mConfigured = true;
        } else if (oid == mBoundSeat && op == 0 /* capabilities */ && plen >= 4) {
            uint32_t caps = 0;
            memcpy(&caps, p, 4);
            ALOGI("wl_wire: wl_seat.capabilities=0x%x (kbd=%d touch=%d)",
                  caps, (caps & 2) ? 1 : 0, (caps & 4) ? 1 : 0);
            if ((caps & 2) && !mKeyboardId) {
                std::lock_guard<std::mutex> lock(mSendMu);
                if (!mKeyboardId) {
                    mKeyboardId = allocIdLocked();
                    sendMsgLocked(mBoundSeat, 1 /* get_keyboard */, {mKeyboardId});
                    ALOGI("wl_wire: bound wl_keyboard id=%u", mKeyboardId);
                }
            }
        } else if (oid == mKeyboardId) {
            if (op == 1 /* enter */ && plen >= 8) {
                uint32_t kbd_surf = 0;
                memcpy(&kbd_surf, p + 4, 4);
                std::string app_id;
                bool need_switch = false;
                {
                    std::lock_guard<std::mutex> lock(mSendMu);
                    auto it = mSurfToApp.find(kbd_surf);
                    if (it != mSurfToApp.end()) {
                        app_id = it->second;
                        // Trigger focus/resume both when switching apps AND when returning
                        // to the same parked app after Recents (mFrozen == true).
                        need_switch = (kbd_surf != mActiveSurfaceId) || mFrozen;
                    }
                }
                ALOGI("wl_wire: wl_keyboard.enter app=%s surf=%u need_switch=%d",
                      app_id.c_str(), kbd_surf, need_switch ? 1 : 0);
                if (need_switch && !app_id.empty() && mOnWindowFocus) {
                    mOnWindowFocus(app_id);
                }
            } else if (op == 2 /* leave */ && plen >= 8) {
                uint32_t kbd_surf = 0;
                memcpy(&kbd_surf, p + 4, 4);
                std::string app_id;
                bool was_active = false;
                {
                    std::lock_guard<std::mutex> lock(mSendMu);
                    auto it = mSurfToApp.find(kbd_surf);
                    if (it != mSurfToApp.end()) {
                        app_id = it->second;
                        was_active = (kbd_surf == mActiveSurfaceId);
                    }
                    if (was_active) {
                        mFrozen = true;
                    }
                }
                ALOGI("wl_wire: wl_keyboard.leave app=%s surf=%u was_active=%d",
                      app_id.c_str(), kbd_surf, was_active ? 1 : 0);
                if (was_active && !app_id.empty()) {
                    ALOGI("HybrisDroidLeave: %s", app_id.c_str());
                }
            }
        } else if (oid == mTouchId && mOnTouch) {
            TouchEvent ev{};
            if (op == 0 /* down */ && plen >= 24) {
                uint32_t touch_surf = 0;
                int32_t fx = 0, fy = 0;
                ev.type = TouchEvent::DOWN;
                memcpy(&ev.time_ms, p + 4, 4);
                memcpy(&touch_surf, p + 8, 4);
                memcpy(&ev.id, p + 12, 4);
                memcpy(&fx, p + 16, 4);
                memcpy(&fy, p + 20, 4);
                ev.x = fx / 256.0f;
                ev.y = fy / 256.0f;
                std::string focused_app;
                {
                    std::lock_guard<std::mutex> lock(mSendMu);
                    if (touch_surf && touch_surf != mActiveSurfaceId) {
                        auto it = mSurfToApp.find(touch_surf);
                        if (it != mSurfToApp.end()) {
                            focused_app = it->second;
                        }
                    }
                }
                if (!focused_app.empty()) {
                    ALOGI("wl_wire: wl_touch.down requesting switch -> app=%s surf=%u",
                          focused_app.c_str(), touch_surf);
                    if (mOnWindowFocus) mOnWindowFocus(focused_app);
                }
                mOnTouch(ev);
            } else if (op == 1 /* up */ && plen >= 12) {
                ev.type = TouchEvent::UP;
                memcpy(&ev.time_ms, p + 4, 4);
                memcpy(&ev.id, p + 8, 4);
                mOnTouch(ev);
            } else if (op == 2 /* motion */ && plen >= 16) {
                int32_t fx = 0, fy = 0;
                ev.type = TouchEvent::MOTION;
                memcpy(&ev.time_ms, p, 4);
                memcpy(&ev.id, p + 4, 4);
                memcpy(&fx, p + 8, 4);
                memcpy(&fy, p + 12, 4);
                ev.x = fx / 256.0f;
                ev.y = fy / 256.0f;
                mOnTouch(ev);
            } else if (op == 3 /* frame */) {
                ev.type = TouchEvent::FRAME;
                mOnTouch(ev);
            } else if (op == 4 /* cancel */) {
                ev.type = TouchEvent::CANCEL;
                mOnTouch(ev);
            }
        } else if (oid == mDataDeviceId) {
            if (op == 0 /* data_offer */ && plen >= 4) {
                uint32_t offer_id = 0;
                memcpy(&offer_id, p, 4);
                mDataOfferMime[offer_id] = "";
            } else if (op == 5 /* selection */ && plen >= 4) {
                uint32_t offer_id = 0;
                memcpy(&offer_id, p, 4);
                auto it = offer_id ? mDataOfferMime.find(offer_id) : mDataOfferMime.end();
                if (it != mDataOfferMime.end() && !it->second.empty()) {
                    std::string mime = it->second;
                    mDataOfferMime.erase(it);
                    int pfd[2] = {-1, -1};
                    if (pipe2(pfd, O_CLOEXEC) == 0) {
                        {
                            std::lock_guard<std::mutex> lock(mSendMu);
                            std::vector<uint32_t> words;
                            uint32_t slen = static_cast<uint32_t>(mime.size() + 1);
                            uint32_t padded = (slen + 3) & ~3u;
                            words.resize(1 + padded / 4, 0);
                            words[0] = slen;
                            memcpy(words.data() + 1, mime.data(), mime.size());
                            sendMsgWithFdLocked(offer_id, 1 /* receive */, words, pfd[1]);
                            sendMsgLocked(offer_id, 2 /* destroy */, {});
                            ::close(pfd[1]);
                        }
                        int rfd = pfd[0];
                        std::thread([rfd]() {
                            std::string data;
                            data.reserve(1024);
                            char buf[4096];
                            struct pollfd pf{};
                            pf.fd = rfd;
                            pf.events = POLLIN;
                            while (data.size() < 65536) {
                                int rc = poll(&pf, 1, 500);
                                if (rc <= 0) break;
                                ssize_t n = ::read(rfd, buf, sizeof(buf));
                                if (n <= 0) break;
                                data.append(buf, static_cast<size_t>(n));
                            }
                            ::close(rfd);
                            if (data.empty()) return;
                            const char* tmp = "/data/local/tmp/hybrisdroid_clip_in.tmp";
                            const char* dst = "/data/local/tmp/hybrisdroid_clip_in";
                            int wfd = ::open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
                            if (wfd >= 0) {
                                (void)::write(wfd, data.data(), data.size());
                                ::close(wfd);
                                ::rename(tmp, dst);
                                ALOGI("wl_wire: captured %zu chars from Sailfish clipboard", data.size());
                            }
                        }).detach();
                    }
                }
            }
        } else if (mDataOfferMime.count(oid) && op == 0 /* wl_data_offer.offer */ && plen >= 4) {
            uint32_t slen = 0;
            memcpy(&slen, p, 4);
            if (slen > 1 && 4 + slen <= plen) {
                std::string mime(reinterpret_cast<const char*>(p + 4), slen - 1);
                if (mime == "text/plain;charset=utf-8") {
                    mDataOfferMime[oid] = mime;
                } else if (mime == "text/plain" && mDataOfferMime[oid].empty()) {
                    mDataOfferMime[oid] = mime;
                }
            }
        } else if (op == 0 /* wl_buffer.release or wl_callback.done */) {
            if (oid != mRegistryId && oid != mBoundXdg && oid != mXdgSurfaceId &&
                oid != mXdgToplevelId && !mShellSurfaceIds.count(oid) &&
                !mExtSurfaceIds.count(oid) && oid != mTouchId && oid != mKeyboardId &&
                oid != mDataDeviceId && !mDataOfferMime.count(oid) && oid != 1) {
                bool isKnown = false;
                {
                    std::lock_guard<std::mutex> lock(mBufMu);
                    isKnown = mKnownBuffers.count(oid) != 0;
                }
                if (mOnBufferRelease && isKnown) {
                    mOnBufferRelease(oid);
                } else {
                    mSyncDone = true;
                }
            }
        }
    }

    int mFd = -1;
    std::mutex mSendMu;
    uint32_t mNextId = 2;
    uint32_t mRegistryId = 0;
    uint32_t mCompositorId = 0, mCompositorVer = 0;
    uint32_t mAndroidWleglId = 0, mWleglVer = 0;
    uint32_t mShmId = 0;
    uint32_t mQtSurfExtId = 0;
    uint32_t mWlShellId = 0;
    uint32_t mXdgWmBaseId = 0, mXdgVer = 0;
    uint32_t mSeatId = 0, mSeatVer = 0;

    uint32_t mBoundCompositor = 0;
    uint32_t mBoundWlegl = 0;
    uint32_t mBoundShm = 0;
    uint32_t mBoundQtSurfExt = 0;
    uint32_t mBoundWlShell = 0;
    uint32_t mShellSurfaceId = 0;
    uint32_t mBoundXdg = 0;
    uint32_t mBoundSeat = 0;
    uint32_t mTouchId = 0;
    uint32_t mKeyboardId = 0;
    uint32_t mDataDevMgrId = 0;
    uint32_t mBoundDataDevMgr = 0;
    uint32_t mDataDeviceId = 0;
    std::map<uint32_t, std::string> mDataOfferMime;
    uint32_t mSurfaceId = 0;
    uint32_t mXdgSurfaceId = 0;
    uint32_t mXdgToplevelId = 0;

    struct Window {
        uint32_t surface_id = 0;
        uint32_t shell_surface_id = 0;
        uint32_t ext_surface_id = 0;
    };
    uint32_t mActiveSurfaceId = 0;
    std::string mActiveAppId;
    std::map<std::string, Window> mWindows;
    std::set<uint32_t> mShellSurfaceIds;
    std::set<uint32_t> mExtSurfaceIds;
    std::map<uint32_t, std::string> mExtSurfToApp;
    std::map<uint32_t, std::string> mSurfToApp;

    bool mSyncDone = false;
    bool mConfigured = false;
    bool mFrozen = false;
    std::vector<uint8_t> mInBuf;
    std::mutex mBufMu;
    std::map<uint32_t, bool> mKnownBuffers;
    std::function<void(uint32_t)> mOnBufferRelease;
    std::function<void(const TouchEvent&)> mOnTouch;
    std::function<void(const std::string&)> mOnWindowClose;
    std::function<void(const std::string&)> mOnWindowFocus;

   public:
    void trackBuffer(uint32_t buf_id) {
        std::lock_guard<std::mutex> lock(mBufMu);
        mKnownBuffers[buf_id] = true;
    }
    void untrackBuffer(uint32_t buf_id) {
        std::lock_guard<std::mutex> lock(mBufMu);
        mKnownBuffers.erase(buf_id);
    }
};

}  // namespace hybrisdroid::wl
