/*
 * HybrisDroid IHighTouchPollingRate HIDL Stub (Chapter 3)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers vendor.lineage.touch@1.0::IHighTouchPollingRate/default over
 * hwbinder inside the isolated container so LineageOS 21 system_server finishes
 * onSystemReady() without touching host touch-panel /proc or /sys nodes.
 * Sailfish OS retains exclusive ownership of touchscreen hardware.
 */

#define LOG_TAG "hybrisdroid-lineage-touch"

#include <hidl/HidlTransportSupport.h>
#include <log/log.h>
#include <vendor/lineage/touch/1.0/IHighTouchPollingRate.h>

using android::hardware::Return;
using vendor::lineage::touch::V1_0::IHighTouchPollingRate;

namespace {

class HybrisDroidHighTouchPollingRate final : public IHighTouchPollingRate {
   public:
    Return<bool> isEnabled() override { return false; }
    Return<bool> setEnabled(bool /*enabled*/) override { return false; }
};

}  // namespace

int main() {
    android::hardware::configureRpcThreadpool(1, true /* callerWillJoin */);

    android::sp<IHighTouchPollingRate> svc = new HybrisDroidHighTouchPollingRate();
    if (svc->registerAsService() != android::NO_ERROR) {
        ALOGE("Failed to register vendor.lineage.touch@1.0::IHighTouchPollingRate/default");
        return 1;
    }

    ALOGI("Registered isolated 'vendor.lineage.touch@1.0::IHighTouchPollingRate/default' stub");
    android::hardware::joinRpcThreadpool();
    return 0;
}
