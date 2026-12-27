/*
 * HybrisDroid IGateKeeperService Binder Stub (Chapter 3)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers "android.service.gatekeeper.IGateKeeperService" inside the isolated
 * container so BiometricService completes startup without requiring QTI TEE.
 */

#define LOG_TAG "hybrisdroid-gatekeeper"

#include <binder/Binder.h>
#include <binder/IPCThreadState.h>
#include <binder/IServiceManager.h>
#include <binder/Parcel.h>
#include <binder/ProcessState.h>
#include <log/log.h>

namespace {

class HybrisDroidGateKeeper final : public android::BBinder {
   public:
    android::status_t onTransact(uint32_t code, const android::Parcel& data,
                                 android::Parcel* reply, uint32_t flags) override {
        if (code == INTERFACE_TRANSACTION) {
            reply->writeString16(android::String16("android.service.gatekeeper.IGateKeeperService"));
            return android::NO_ERROR;
        }
        (void)data;
        (void)flags;
        if (reply) {
            // No exception (0) + null/0 default return value
            reply->writeNoException();
            reply->writeInt64(0);
        }
        return android::NO_ERROR;
    }
};

}  // namespace

int main() {
    android::sp<android::ProcessState> proc(android::ProcessState::self());
    proc->startThreadPool();

    android::sp<HybrisDroidGateKeeper> gk = new HybrisDroidGateKeeper();
    auto sm = android::defaultServiceManager();
    sm->addService(android::String16("android.service.gatekeeper.IGateKeeperService"), gk);

    ALOGI("Registered isolated 'android.service.gatekeeper.IGateKeeperService' stub");
    android::IPCThreadState::self()->joinThreadPool();
    return 0;
}
