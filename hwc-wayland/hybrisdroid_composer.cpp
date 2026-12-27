/*
 * HybrisDroid IComposer@2.1 HIDL Service (Stage 4a: headless boot & SurfaceFlinger bringup)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers android.hardware.graphics.composer@2.1::IComposer/default over hwbinder
 * so Android 14 SurfaceFlinger and DisplayManagerService boot cleanly inside our
 * isolated LXC container without touching Sailfish Lipstick's physical DRM/KMS display.
 *
 * Stage 4b plugs libhybris android_wlegl (wayland-android.xml) directly into
 * presentDisplay() for zero-copy Qualcomm gralloc buffer presentation on Lipstick.
 */

#define LOG_TAG "hybrisdroid-composer"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include <android/hardware/graphics/composer/2.1/IComposer.h>
#include <composer-hal/2.1/Composer.h>
#include <composer-hal/2.1/ComposerHal.h>
#include <hidl/HidlTransportSupport.h>
#include <log/log.h>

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
constexpr Config kDefaultConfig = 1;
constexpr int32_t kWidth = 1080;
constexpr int32_t kHeight = 2400;
constexpr int32_t kVsyncPeriodNs = 16666666;  // 60 Hz
constexpr int32_t kDpiX = 391000;             // ~391 dpi * 1000
constexpr int32_t kDpiY = 391000;

class HybrisDroidComposerHal final : public ComposerHal {
   public:
    HybrisDroidComposerHal() = default;
    ~HybrisDroidComposerHal() override { stopVsyncThread(); }

    bool hasCapability(hwc2_capability_t /*capability*/) override { return false; }

    std::string dumpDebugInfo() override {
        return "HybrisDroid Composer@2.1 (headless bootstrap mode, 1080x2400@60Hz)\n";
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
        *outConfig = kDefaultConfig;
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
        if (config != kDefaultConfig) return Error::BAD_CONFIG;
        switch (attr) {
            case IComposerClient::Attribute::WIDTH:
                *outValue = kWidth;
                return Error::NONE;
            case IComposerClient::Attribute::HEIGHT:
                *outValue = kHeight;
                return Error::NONE;
            case IComposerClient::Attribute::VSYNC_PERIOD:
                *outValue = kVsyncPeriodNs;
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
        *outConfigs = {kDefaultConfig};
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
        return config == kDefaultConfig ? Error::NONE : Error::BAD_CONFIG;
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

    Error setClientTarget(Display display, buffer_handle_t /*target*/, int32_t acquireFence,
                          int32_t /*dataspace*/, const std::vector<hwc_rect_t>& /*damage*/) override {
        if (acquireFence >= 0) close(acquireFence);
        return display == kPrimaryDisplay ? Error::NONE : Error::BAD_DISPLAY;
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
        outChangedLayers->clear();
        outCompositionTypes->clear();
        *outDisplayRequestMask = 0;
        outRequestedLayers->clear();
        outRequestMasks->clear();
        return Error::NONE;
    }

    Error acceptDisplayChanges(Display display) override {
        return display == kPrimaryDisplay ? Error::NONE : Error::BAD_DISPLAY;
    }

    Error presentDisplay(Display display, int32_t* outPresentFence, std::vector<Layer>* outLayers,
                         std::vector<int32_t>* outReleaseFences) override {
        if (display != kPrimaryDisplay) return Error::BAD_DISPLAY;
        *outPresentFence = -1;
        outLayers->clear();
        outReleaseFences->clear();
        // Stage 4b: forward client target / layer buffer_handle_t to Sailfish Lipstick via android_wlegl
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
    Error setLayerCompositionType(Display /*display*/, Layer /*layer*/, int32_t /*type*/) override {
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
                std::this_thread::sleep_for(std::chrono::nanoseconds(kVsyncPeriodNs));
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

    std::mutex mCallbackMutex;
    EventCallback* mCallback = nullptr;

    std::mutex mStateMutex;
    Layer mNextLayerId = 1;
    std::set<Layer> mLayers;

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
