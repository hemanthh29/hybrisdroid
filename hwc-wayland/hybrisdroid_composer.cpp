/*
 * HybrisDroid IComposer@2.1 HIDL Service (Stage 4b: zero-copy android_wlegl v2)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers android.hardware.graphics.composer@2.1::IComposer/default over hwbinder
 * and presents SurfaceFlinger's Adreno-composited clientTarget buffer directly to
 * Sailfish Lipstick (/run/xdg/wayland-0) via libhybris android_wlegl v2 + xdg_wm_base.
 *
 * Zero CPU pixel copy. Zero GBM/Mesa/llvmpipe.
 */

#define LOG_TAG "hybrisdroid-composer"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <poll.h>
#include <set>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include <android/hardware/graphics/composer/2.1/IComposer.h>
#include <composer-hal/2.1/Composer.h>
#include <composer-hal/2.1/ComposerHal.h>
#include <hidl/HidlTransportSupport.h>
#include <log/log.h>

#include "wl_wire.h"

using android::hardware::hidl_string;
using android::hardware::hidl_vec;
using android::hardware::graphics::common::V1_0::ColorMode;
using android::hardware::graphics::common::V1_0::Dataspace;
using android::hardware::graphics::common::V1_0::Hdr;
using android::hardware::graphics::common::V1_0::PixelFormat;
using android::hardware::graphics::composer::V2_1::Config;
using android::hardware::graphics::composer::V2_1::Display;
using android::hardware::graphics::composer::V2_1::Error;
using android::hardware::graphics::composer::V2_1::IComposer;
using android::hardware::graphics::composer::V2_1::IComposerCallback;
using android::hardware::graphics::composer::V2_1::IComposerClient;
using android::hardware::graphics::composer::V2_1::Layer;
using android::hardware::graphics::composer::V2_1::hal::Composer;
using android::hardware::graphics::composer::V2_1::hal::ComposerHal;

namespace {

constexpr Display kPrimaryDisplay = 1;
constexpr Config kConfig60 = 1;
constexpr Config kConfig120 = 2;
constexpr Config kDefaultConfig = kConfig120;
constexpr int32_t kWidth = 1080;
constexpr int32_t kHeight = 2400;
constexpr int32_t kVsync60Ns = 16666666;   // 60 Hz
constexpr int32_t kVsync120Ns = 8333333;   // 120 Hz
constexpr int32_t kDpiX = 391000;          // ~391 dpi * 1000
constexpr int32_t kDpiY = 391000;

static int32_t vsyncNsForConfig(Config cfg) {
    return cfg == kConfig120 ? kVsync120Ns : kVsync60Ns;
}

constexpr const char* kWaylandSocket = "/run/xdg/wayland-0";
constexpr const char* kInputSocket = "/dev/socket/hybrisdroid_input";
constexpr const char* kWmSocket = "/dev/socket/hybrisdroid_wm";
constexpr int32_t kQtiGrallocMagic = 0x676d736d;  // 'gmsm'
constexpr int32_t kGrallocUsageHwRender = 0x00000200;

struct __attribute__((packed)) InputPacket {
    int32_t type;
    int32_t id;
    uint32_t time_ms;
    float x;
    float y;
};

class HybrisDroidComposerHal final : public ComposerHal {
   public:
    HybrisDroidComposerHal() {
        mInputFd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        memset(&mInputAddr, 0, sizeof(mInputAddr));
        mInputAddr.sun_family = AF_UNIX;
        strncpy(mInputAddr.sun_path, kInputSocket, sizeof(mInputAddr.sun_path) - 1);

        mWl.setBufferReleaseCallback([this](uint32_t buf_id) {
            bool cached = false;
            {
                std::lock_guard<std::mutex> lock(mBufCacheMutex);
                for (auto& kv : mBufCache) {
                    if (kv.second.bufId == buf_id) {
                        kv.second.inFlight = false;
                        cached = true;
                        break;
                    }
                }
            }
            if (!cached) {
                mWl.untrackBuffer(buf_id);
                mWl.destroyBuffer(buf_id);
            }
        });
        mWl.setTouchCallback([this](const hybrisdroid::wl::TouchEvent& ev) {
            if (mInputFd < 0 || ev.type == hybrisdroid::wl::TouchEvent::FRAME) return;
            InputPacket pkt{static_cast<int32_t>(ev.type), ev.id, ev.time_ms, ev.x, ev.y};
            ::sendto(mInputFd, &pkt, sizeof(pkt), MSG_DONTWAIT,
                     reinterpret_cast<const struct sockaddr*>(&mInputAddr), sizeof(mInputAddr));
        });
        connectWayland();
        startWmControlThread();
    }
    ~HybrisDroidComposerHal() override {
        stopVsyncThread();
        mWlThreadStop.store(true);
        if (mWmThread.joinable()) mWmThread.join();
        if (mWlThread.joinable()) mWlThread.join();
        if (mWmFd >= 0) ::close(mWmFd);
        if (mInputFd >= 0) ::close(mInputFd);
    }

    bool hasCapability(hwc2_capability_t /*capability*/) override { return false; }

    std::string dumpDebugInfo() override {
        return std::string("HybrisDroid Composer@2.1 (android_wlegl v2, connected=") +
               (mWl.isConnected() ? "true" : "false") + ", frames=" +
               std::to_string(mFramesPresented.load()) + ", cache_hits=" +
               std::to_string(mCacheHits.load()) + ", cache_misses=" +
               std::to_string(mCacheMisses.load()) + ")\n";
    }

    void registerEventCallback(EventCallback* callback) override {
        std::lock_guard<std::mutex> lock(mCallbackMutex);
        mCallback = callback;
        if (mCallback) {
            ALOGI("onHotplug(display=%" PRIu64 ", CONNECTED)", kPrimaryDisplay);
            mCallback->onHotplug(kPrimaryDisplay, IComposerCallback::Connection::CONNECTED);
        }
    }

    void unregisterEventCallback() override {
        stopVsyncThread();
        std::lock_guard<std::mutex> lock(mCallbackMutex);
        mCallback = nullptr;
    }

    uint32_t getMaxVirtualDisplayCount() override { return 0; }

    Error createVirtualDisplay(uint32_t /*width*/, uint32_t /*height*/, PixelFormat* /*format*/,
                               Display* /*outDisplay*/) override {
        return Error::UNSUPPORTED;
    }

    Error destroyVirtualDisplay(Display /*display*/) override { return Error::BAD_DISPLAY; }

    Error createLayer(Display display, Layer* outLayer) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        std::lock_guard<std::mutex> lock(mStateMutex);
        Layer id = mNextLayerId++;
        mLayers.insert(id);
        *outLayer = id;
        return Error::NONE;
    }

    Error destroyLayer(Display display, Layer layer) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        std::lock_guard<std::mutex> lock(mStateMutex);
        return mLayers.erase(layer) ? Error::NONE : Error::BAD_LAYER;
    }

    Error getActiveConfig(Display display, Config* outConfig) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        *outConfig = mActiveConfig.load();
        return Error::NONE;
    }

    Error getClientTargetSupport(Display display, uint32_t /*width*/, uint32_t /*height*/,
                                 PixelFormat format, Dataspace /*dataspace*/) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        if (format == PixelFormat::RGBA_8888 || format == PixelFormat::RGBX_8888) {
            return Error::NONE;
        }
        return Error::UNSUPPORTED;
    }

    Error getColorModes(Display display, hidl_vec<ColorMode>* outModes) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        *outModes = {ColorMode::NATIVE};
        return Error::NONE;
    }

    Error getDisplayAttribute(Display display, Config config, IComposerClient::Attribute attr,
                              int32_t* outValue) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        if (config != kConfig60 && config != kConfig120) return Error::BAD_CONFIG;
        switch (attr) {
            case IComposerClient::Attribute::WIDTH:
                *outValue = kWidth;
                return Error::NONE;
            case IComposerClient::Attribute::HEIGHT:
                *outValue = kHeight;
                return Error::NONE;
            case IComposerClient::Attribute::VSYNC_PERIOD:
                *outValue = vsyncNsForConfig(config);
                return Error::NONE;
            case IComposerClient::Attribute::DPI_X:
                *outValue = kDpiX;
                return Error::NONE;
            case IComposerClient::Attribute::DPI_Y:
                *outValue = kDpiY;
                return Error::NONE;
            default:
                return Error::BAD_PARAMETER;
        }
    }

    Error getDisplayConfigs(Display display, hidl_vec<Config>* outConfigs) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        *outConfigs = {kConfig60, kConfig120};
        return Error::NONE;
    }

    Error getDisplayName(Display display, hidl_string* outName) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        *outName = "HybrisDroid Primary";
        return Error::NONE;
    }

    Error getDisplayType(Display display, IComposerClient::DisplayType* outType) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        *outType = IComposerClient::DisplayType::PHYSICAL;
        return Error::NONE;
    }

    Error getDozeSupport(Display display, bool* outSupport) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        *outSupport = false;
        return Error::NONE;
    }

    Error getHdrCapabilities(Display display, hidl_vec<Hdr>* outTypes, float* outMaxLum,
                             float* outMaxAvgLum, float* outMinLum) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        *outTypes = {};
        *outMaxLum = 0.0f;
        *outMaxAvgLum = 0.0f;
        *outMinLum = 0.0f;
        return Error::NONE;
    }

    Error setActiveConfig(Display display, Config config) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        if (config != kConfig60 && config != kConfig120) return Error::BAD_CONFIG;
        mActiveConfig.store(config);
        mActiveVsyncNs.store(vsyncNsForConfig(config));
        ALOGI("HybrisDroidRefresh: %s", config == kConfig120 ? "120Hz" : "60Hz");
        return Error::NONE;
    }

    Error setColorMode(Display display, ColorMode /*mode*/) override {
        return display == kPrimaryDisplay ? Error::NONE : Error::BAD_DISPLAY;
    }

    Error setPowerMode(Display display, IComposerClient::PowerMode /*mode*/) override {
        return display == kPrimaryDisplay ? Error::NONE : Error::BAD_DISPLAY;
    }

    Error setVsyncEnabled(Display display, IComposerClient::Vsync enabled) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        if (enabled == IComposerClient::Vsync::ENABLE) {
            startVsyncThread();
        } else if (enabled == IComposerClient::Vsync::DISABLE) {
            stopVsyncThread();
        } else {
            return Error::BAD_PARAMETER;
        }
        return Error::NONE;
    }

    Error setColorTransform(Display display, const float* /*matrix*/, int32_t /*hint*/) override {
        return display == kPrimaryDisplay ? Error::NONE : Error::BAD_DISPLAY;
    }

    Error setClientTarget(Display display, buffer_handle_t target, int32_t acquireFence,
                          int32_t /*dataspace*/, const std::vector<hwc_rect_t>& /*damage*/) override {
        if (display != kPrimaryDisplay) {
            if (acquireFence >= 0) ::close(acquireFence);
            return Error::BAD_DISPLAY;
        }
        std::lock_guard<std::mutex> lock(mStateMutex);
        if (mPendingAcquireFence >= 0) ::close(mPendingAcquireFence);
        mPendingAcquireFence = acquireFence;
        mClientTarget = target;
        return Error::NONE;
    }

    Error setOutputBuffer(Display /*display*/, buffer_handle_t /*buffer*/,
                          int32_t releaseFence) override {
        if (releaseFence >= 0) close(releaseFence);
        return Error::BAD_DISPLAY;
    }

    Error validateDisplay(Display display, std::vector<Layer>* outChangedLayers,
                          std::vector<IComposerClient::Composition>* outCompositionTypes,
                          uint32_t* outDisplayRequestMask, std::vector<Layer>* outRequestedLayers,
                          std::vector<uint32_t>* outRequestMasks) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        std::lock_guard<std::mutex> lock(mStateMutex);
        outChangedLayers->clear();
        outCompositionTypes->clear();
        // Ask SurfaceFlinger to GPU-composite all layers into clientTarget (zero-copy single surface)
        for (const auto& [id, comp] : mLayerCompTypes) {
            if (comp != IComposerClient::Composition::CLIENT) {
                outChangedLayers->push_back(id);
                outCompositionTypes->push_back(IComposerClient::Composition::CLIENT);
            }
        }
        *outDisplayRequestMask = 0;
        outRequestedLayers->clear();
        outRequestMasks->clear();
        return Error::NONE;
    }

    Error acceptDisplayChanges(Display display) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        std::lock_guard<std::mutex> lock(mStateMutex);
        for (auto& [id, comp] : mLayerCompTypes) {
            comp = IComposerClient::Composition::CLIENT;
        }
        return Error::NONE;
    }

    Error presentDisplay(Display display, int32_t* outPresentFence, std::vector<Layer>* outLayers,
                         std::vector<int32_t>* outReleaseFences) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        *outPresentFence = -1;
        outLayers->clear();
        outReleaseFences->clear();

        buffer_handle_t target = nullptr;
        int32_t acquireFence = -1;
        {
            std::lock_guard<std::mutex> lock(mStateMutex);
            target = mClientTarget;
            acquireFence = mPendingAcquireFence;
            mPendingAcquireFence = -1;
        }

        // Wait on acquireFence before handing buffer to Lipstick (sync_file contract).
        // Return the signaled sync_file fd as outPresentFence so SurfaceFlinger's
        // Scheduler::trackPendingFrame() receives a valid signaled fence instead of -1
        // (eliminates 120 Hz "Invalid present fence" error spam on every device).
        if (acquireFence >= 0) {
            struct pollfd pfd = {acquireFence, POLLIN, 0};
            ::poll(&pfd, 1, 50);
            *outPresentFence = acquireFence;
        }

        if (!target || target->numFds <= 0) return Error::NONE;
        if (!mWl.isConnected() && !connectWayland()) return Error::NONE;

        const int* fds = target->data;
        const int32_t* ints = target->data + target->numFds;

        int32_t width = kWidth;
        int32_t height = kHeight;
        int32_t stride = kWidth;
        int32_t format = static_cast<int32_t>(PixelFormat::RGBA_8888);
        if (target->numInts >= 7 && ints[0] == kQtiGrallocMagic) {
            stride = ints[2];
            int32_t aligned_h = ints[3];
            width = ints[4] > 0 ? ints[4] : stride;
            height = ints[5] > 0 ? ints[5] : aligned_h;
            format = ints[6];
        }

        uint64_t frame = ++mFramesPresented;
        if (frame == 1 || frame % 120 == 0) {
            ALOGI("presentDisplay frame=%" PRIu64 " fds=%d ints=%d magic=0x%x %dx%d stride=%d fmt=%d",
                  frame, target->numFds, target->numInts,
                  target->numInts >= 1 ? ints[0] : 0, width, height, stride, format);
        }

        if (mWl.isFrozen() || !mWl.hasActiveSurface()) {
            return Error::NONE;
        }
        // Hold commits during a Recents card switch until Android's task
        // matches the newly tapped card (safety timeout prevents deadlock).
        {
            std::lock_guard<std::mutex> lock(mFocusGateMu);
            if (!mAwaitingFocusApp.empty()) {
                auto elapsed = std::chrono::steady_clock::now() - mFocusGateSince;
                if (elapsed < std::chrono::milliseconds(800)) {
                    return Error::NONE;
                }
                ALOGW("focus gate timeout for %s — resuming commits", mAwaitingFocusApp.c_str());
                mAwaitingFocusApp.clear();
            }
        }
        uint32_t buf_id = getOrCreateWlBuffer(fds, target->numFds, ints, target->numInts,
                                              width, height, stride, format, frame);
        if (buf_id) {
            mWl.attachAndCommit(buf_id, width, height);
        } else {
            ALOGE("android_wlegl createAndroidBuffer failed on frame %" PRIu64, frame);
        }
        return Error::NONE;
    }

    Error setLayerCursorPosition(Display /*display*/, Layer /*layer*/, int32_t /*x*/,
                                 int32_t /*y*/) override {
        return Error::NONE;
    }

    Error setLayerBuffer(Display /*display*/, Layer /*layer*/, buffer_handle_t /*buffer*/,
                         int32_t acquireFence) override {
        if (acquireFence >= 0) close(acquireFence);
        return Error::NONE;
    }

    Error setLayerSurfaceDamage(Display /*display*/, Layer /*layer*/,
                                const std::vector<hwc_rect_t>& /*damage*/) override {
        return Error::NONE;
    }
    Error setLayerBlendMode(Display /*display*/, Layer /*layer*/, int32_t /*mode*/) override {
        return Error::NONE;
    }
    Error setLayerColor(Display /*display*/, Layer /*layer*/,
                        IComposerClient::Color /*color*/) override {
        return Error::NONE;
    }
    Error setLayerCompositionType(Display /*display*/, Layer layer, int32_t type) override {
        std::lock_guard<std::mutex> lock(mStateMutex);
        mLayerCompTypes[layer] = static_cast<IComposerClient::Composition>(type);
        return Error::NONE;
    }
    Error setLayerDataspace(Display /*display*/, Layer /*layer*/, int32_t /*dataspace*/) override {
        return Error::NONE;
    }
    Error setLayerDisplayFrame(Display /*display*/, Layer /*layer*/,
                               const hwc_rect_t& /*frame*/) override {
        return Error::NONE;
    }
    Error setLayerPlaneAlpha(Display /*display*/, Layer /*layer*/, float /*alpha*/) override {
        return Error::NONE;
    }
    Error setLayerSidebandStream(Display /*display*/, Layer /*layer*/,
                                 buffer_handle_t /*stream*/) override {
        return Error::UNSUPPORTED;
    }
    Error setLayerSourceCrop(Display /*display*/, Layer /*layer*/,
                             const hwc_frect_t& /*crop*/) override {
        return Error::NONE;
    }
    Error setLayerTransform(Display /*display*/, Layer /*layer*/, int32_t /*transform*/) override {
        return Error::NONE;
    }
    Error setLayerVisibleRegion(Display /*display*/, Layer /*layer*/,
                                const std::vector<hwc_rect_t>& /*visible*/) override {
        return Error::NONE;
    }
    Error setLayerZOrder(Display /*display*/, Layer /*layer*/, uint32_t /*z*/) override {
        return Error::NONE;
    }

   private:
    void startVsyncThread() {
        bool expected = false;
        if (!mVsyncRunning.compare_exchange_strong(expected, true)) return;
        mVsyncThread = std::thread([this]() {
            while (mVsyncRunning.load()) {
                std::this_thread::sleep_for(std::chrono::nanoseconds(mActiveVsyncNs.load()));
                auto now = std::chrono::steady_clock::now().time_since_epoch();
                int64_t ts = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
                std::lock_guard<std::mutex> lock(mCallbackMutex);
                if (mCallback && mVsyncRunning.load()) {
                    mCallback->onVsync(kPrimaryDisplay, ts);
                }
            }
        });
    }

    void stopVsyncThread() {
        bool expected = true;
        if (!mVsyncRunning.compare_exchange_strong(expected, false)) return;
        if (mVsyncThread.joinable()) mVsyncThread.join();
    }

    bool connectWayland() {
        if (mWl.isConnected()) return true;
        {
            std::lock_guard<std::mutex> lock(mBufCacheMutex);
            mBufCache.clear();
        }
        mWl.setWindowCloseCallback([this](const std::string& app_id) {
            ALOGI("HybrisDroidClose: %s", app_id.c_str());
            mWl.forgetWindow(app_id);
        });
        mWl.setWindowFocusCallback([this](const std::string& app_id) {
            {
                std::lock_guard<std::mutex> lock(mFocusGateMu);
                if (mAwaitingFocusApp == app_id) return;
                mAwaitingFocusApp = app_id;
                mFocusGateSince = std::chrono::steady_clock::now();
            }
            ALOGI("HybrisDroidFocus: %s", app_id.c_str());
        });
        if (!mWl.connect(kWaylandSocket)) {
            ALOGW("Lipstick socket %s unavailable; staying headless for now", kWaylandSocket);
            return false;
        }
        bool expected = false;
        if (mWlThreadStarted.compare_exchange_strong(expected, true)) {
            mWlThread = std::thread([this]() {
                while (!mWlThreadStop.load()) {
                    mWl.dispatch(50);
                }
            });
        }
        return true;
    }

    struct BufCacheKey {
        uint64_t dev = 0;
        uint64_t ino = 0;
        int32_t width = 0;
        int32_t height = 0;
        int32_t stride = 0;
        int32_t format = 0;
        bool operator<(const BufCacheKey& o) const {
            if (ino != o.ino) return ino < o.ino;
            if (dev != o.dev) return dev < o.dev;
            if (width != o.width) return width < o.width;
            if (height != o.height) return height < o.height;
            if (stride != o.stride) return stride < o.stride;
            return format < o.format;
        }
    };
    struct CachedWlBuf {
        uint32_t bufId = 0;
        uint64_t lastUsed = 0;
        bool inFlight = false;
    };
    static constexpr size_t kMaxCachedBuffers = 8;

    uint32_t getOrCreateWlBuffer(const int* fds, int num_fds,
                                 const int32_t* ints, int num_ints,
                                 int32_t width, int32_t height,
                                 int32_t stride, int32_t format, uint64_t frame) {
        struct stat st{};
        bool haveKey = (fds[0] >= 0 && ::fstat(fds[0], &st) == 0 && st.st_ino != 0);
        BufCacheKey key{};
        if (haveKey) {
            key = {static_cast<uint64_t>(st.st_dev), static_cast<uint64_t>(st.st_ino),
                   width, height, stride, format};
            std::lock_guard<std::mutex> lock(mBufCacheMutex);
            auto it = mBufCache.find(key);
            if (it != mBufCache.end()) {
                it->second.lastUsed = frame;
                it->second.inFlight = true;
                mCacheHits.fetch_add(1, std::memory_order_relaxed);
                return it->second.bufId;
            }
        }
        mCacheMisses.fetch_add(1, std::memory_order_relaxed);
        uint32_t buf_id = mWl.createAndroidBuffer(
            fds, num_fds, ints, num_ints,
            width, height, stride, format, kGrallocUsageHwRender);
        if (!buf_id) return 0;
        mWl.trackBuffer(buf_id);
        if (haveKey) {
            std::vector<uint32_t> toDestroy;
            {
                std::lock_guard<std::mutex> lock(mBufCacheMutex);
                while (mBufCache.size() >= kMaxCachedBuffers) {
                    auto victim = mBufCache.end();
                    for (auto it = mBufCache.begin(); it != mBufCache.end(); ++it) {
                        if (!it->second.inFlight &&
                            (victim == mBufCache.end() || it->second.lastUsed < victim->second.lastUsed)) {
                            victim = it;
                        }
                    }
                    if (victim == mBufCache.end()) break;
                    toDestroy.push_back(victim->second.bufId);
                    mBufCache.erase(victim);
                }
                mBufCache[key] = CachedWlBuf{buf_id, frame, true};
            }
            for (uint32_t id : toDestroy) {
                mWl.untrackBuffer(id);
                mWl.destroyBuffer(id);
            }
        }
        return buf_id;
    }

    std::mutex mBufCacheMutex;
    std::map<BufCacheKey, CachedWlBuf> mBufCache;
    std::atomic<uint64_t> mCacheHits{0};
    std::atomic<uint64_t> mCacheMisses{0};

    std::mutex mFocusGateMu;
    std::string mAwaitingFocusApp;
    std::chrono::steady_clock::time_point mFocusGateSince{};

    std::mutex mCallbackMutex;
    EventCallback* mCallback = nullptr;

    std::mutex mStateMutex;
    Layer mNextLayerId = 1;
    std::set<Layer> mLayers;
    std::map<Layer, IComposerClient::Composition> mLayerCompTypes;
    buffer_handle_t mClientTarget = nullptr;
    int32_t mPendingAcquireFence = -1;

    void startWmControlThread() {
        ::unlink(kWmSocket);
        mWmFd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (mWmFd < 0) return;
        struct sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        strncpy(addr.sun_path, kWmSocket, sizeof(addr.sun_path) - 1);
        if (::bind(mWmFd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
            ALOGE("Failed to bind %s: %s", kWmSocket, strerror(errno));
            ::close(mWmFd);
            mWmFd = -1;
            return;
        }
        ::chmod(kWmSocket, 0660);
        ALOGI("WM control socket listening on %s", kWmSocket);
        mWmThread = std::thread([this]() {
            char buf[512];
            while (!mWlThreadStop.load()) {
                struct pollfd pfd{mWmFd, POLLIN, 0};
                int pr = ::poll(&pfd, 1, 200);
                if (pr <= 0 || !(pfd.revents & POLLIN)) continue;
                ssize_t n = ::recv(mWmFd, buf, sizeof(buf) - 1, 0);
                if (n <= 0) continue;
                buf[n] = '\0';
                std::string cmd(buf);
                while (!cmd.empty() && (cmd.back() == '\n' || cmd.back() == '\r')) cmd.pop_back();
                if (cmd == "FREEZE") {
                    mWl.setFrozen(true);
                } else if (cmd == "UNFREEZE") {
                    mWl.setFrozen(false);
                } else if (cmd.rfind("SNAPSHOT ", 0) == 0) {
                    std::string rest = cmd.substr(9);
                    size_t sp = rest.find(' ');
                    std::string app_id = sp == std::string::npos ? rest : rest.substr(0, sp);
                    std::string path = sp == std::string::npos ? "/data/local/tmp/hybrisdroid_snap.raw"
                                                               : rest.substr(sp + 1);
                    if (!app_id.empty()) {
                        mWl.attachShmSnapshot(app_id, path.c_str());
                    }
                } else if (cmd.rfind("WINDOW ", 0) == 0) {
                    std::string rest = cmd.substr(7);
                    size_t sp = rest.find(' ');
                    std::string app_id = sp == std::string::npos ? rest : rest.substr(0, sp);
                    std::string title = sp == std::string::npos ? app_id : rest.substr(sp + 1);
                    if (!app_id.empty()) {
                        mWl.ensureWindow(app_id, title);
                    }
                } else if (cmd.rfind("RAISE ", 0) == 0) {
                    std::string rest = cmd.substr(6);
                    size_t sp = rest.find(' ');
                    std::string app_id = sp == std::string::npos ? rest : rest.substr(0, sp);
                    std::string title = sp == std::string::npos ? app_id : rest.substr(sp + 1);
                    if (!app_id.empty()) {
                        // Reuse existing wl_surface instead of destroying & recreating it
                        // (prevents losing the card's snapshot and stops surface churn).
                        if (!mWl.activateExistingWindow(app_id)) {
                            mWl.raiseWindow(app_id, title);
                        }
                        // Force SurfaceFlinger to immediately attach a buffer to the
                        // wl_surface even if the Android app is idle (Wayland won't map a
                        // bufferless surface).
                        std::lock_guard<std::mutex> lock(mCallbackMutex);
                        if (mCallback) {
                            mCallback->onRefresh(kPrimaryDisplay);
                        }
                    }
                } else if (cmd.rfind("COMMIT_OK ", 0) == 0) {
                    std::string app_id = cmd.substr(10);
                    if (!app_id.empty()) {
                        mWl.activateExistingWindow(app_id);
                        {
                            std::lock_guard<std::mutex> lock(mFocusGateMu);
                            mAwaitingFocusApp.clear();
                        }
                        std::lock_guard<std::mutex> lock(mCallbackMutex);
                        if (mCallback) {
                            mCallback->onRefresh(kPrimaryDisplay);
                        }
                    }
                } else if (cmd.rfind("CLOSE ", 0) == 0) {
                    std::string app_id = cmd.substr(6);
                    if (!app_id.empty()) {
                        mWl.closeWindow(app_id);
                    }
                }
            }
        });
    }

    hybrisdroid::wl::Client mWl;
    int mInputFd = -1;
    int mWmFd = -1;
    struct sockaddr_un mInputAddr{};
    std::atomic<bool> mWlThreadStarted{false};
    std::atomic<bool> mWlThreadStop{false};
    std::thread mWlThread;
    std::thread mWmThread;
    std::atomic<uint64_t> mFramesPresented{0};
    std::atomic<Config> mActiveConfig{kDefaultConfig};
    std::atomic<int32_t> mActiveVsyncNs{vsyncNsForConfig(kDefaultConfig)};

    std::atomic<bool> mVsyncRunning{false};
    std::thread mVsyncThread;
};

}  // namespace

int main() {
    android::hardware::configureRpcThreadpool(4, true /* callerWillJoin */);

    auto hal = std::make_unique<HybrisDroidComposerHal>();
    android::sp<IComposer> composer(Composer::create(std::move(hal)).release());
    if (composer == nullptr) {
        ALOGE("Failed to create IComposer@2.1");
        return 1;
    }
    if (composer->registerAsService() != android::NO_ERROR) {
        ALOGE("Failed to register android.hardware.graphics.composer@2.1::IComposer/default");
        return 1;
    }

    ALOGI("Registered android.hardware.graphics.composer@2.1::IComposer/default");
    android::hardware::joinRpcThreadpool();
    return 1;
}
