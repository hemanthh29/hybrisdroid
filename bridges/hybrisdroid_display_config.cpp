// Minimal vendor.display.config@2.0::IDisplayConfig/default HIDL stub.
// Unblocks Qualcomm CamX (camera.provider@2.4) during camera initialization
// inside the isolated HybrisDroid container with zero host display coupling.

#define LOG_TAG "hybrisdroid-dispconfig"

#include <atomic>
#include <cstring>
#include <hidl/HidlTransportSupport.h>
#include <log/log.h>
#include <vendor/display/config/2.0/IDisplayConfig.h>

using android::sp;
using android::hardware::Return;
using android::hardware::Void;
using android::hardware::configureRpcThreadpool;
using android::hardware::joinRpcThreadpool;
using android::hardware::hidl_handle;
using android::hardware::hidl_string;
using android::hardware::hidl_vec;
using vendor::display::config::V2_0::IDisplayConfig;
using vendor::display::config::V2_0::IDisplayConfigCallback;

namespace {

std::atomic<uint64_t> gNextHandle{1};

struct DisplayConfigStub final : public IDisplayConfig {
    Return<void> registerClient(const hidl_string& clientName,
                                const sp<IDisplayConfigCallback>& /*callback*/,
                                registerClient_cb _hidl_cb) override {
        uint64_t h = gNextHandle.fetch_add(1);
        ALOGI("registerClient(%s) -> handle=%llu", clientName.c_str(),
              static_cast<unsigned long long>(h));
        _hidl_cb(0, h);
        return Void();
    }

    Return<void> perform(uint64_t /*clientHandle*/, uint32_t opCode,
                         const hidl_vec<uint8_t>& /*inputParams*/,
                         const hidl_vec<hidl_handle>& /*inputHandles*/,
                         perform_cb _hidl_cb) override {
        // Return a zero-filled 16-byte buffer (safe null-terminated C-string "" for
        // GetDebugProperty, and safe 0/false for integer/struct out-params).
        hidl_vec<uint8_t> outParams;
        outParams.resize(16);
        memset(outParams.data(), 0, outParams.size());
        hidl_vec<hidl_handle> outHandles;
        ALOGI("perform(opCode=%u) -> ok", opCode);
        _hidl_cb(0, outParams, outHandles);
        return Void();
    }
};

}  // namespace

int main() {
    configureRpcThreadpool(2, true);
    sp<IDisplayConfig> svc = new DisplayConfigStub();
    if (svc->registerAsService("default") != android::OK) {
        ALOGE("Failed to register vendor.display.config@2.0::IDisplayConfig/default");
        return 1;
    }
    ALOGI("hybrisdroid-display-config: registered IDisplayConfig@2.0/default");
    joinRpcThreadpool();
    return 0;
}
