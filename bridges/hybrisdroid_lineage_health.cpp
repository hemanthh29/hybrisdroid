/*
 * HybrisDroid IChargingControl VINTF AIDL Stub (Chapter 3)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers "vendor.lineage.health.IChargingControl/default" inside the
 * isolated container so LineageOS 21 system_server finishes boot without
 * touching host /sys/class/oplus_chg or /sys/class/power_supply nodes.
 * Sailfish OS retains exclusive ownership of battery charging policy.
 */

#define LOG_TAG "hybrisdroid-lineage-health"

#include <android/binder_ibinder.h>
#include <android/binder_manager.h>
#include <android/binder_parcel.h>
#include <android/binder_process.h>
#include <android/binder_stability.h>
#include <log/log.h>
#include <stdint.h>

namespace {

constexpr const char* kDescriptor = "vendor.lineage.health.IChargingControl";
constexpr const char* kInstance = "vendor.lineage.health.IChargingControl/default";

// AIDL transaction codes for vendor.lineage.health.IChargingControl (V1)
constexpr transaction_code_t kTxGetChargingEnabled = FIRST_CALL_TRANSACTION + 0;
constexpr transaction_code_t kTxSetChargingEnabled = FIRST_CALL_TRANSACTION + 1;
constexpr transaction_code_t kTxSetChargingDeadline = FIRST_CALL_TRANSACTION + 2;
constexpr transaction_code_t kTxGetSupportedMode = FIRST_CALL_TRANSACTION + 3;
constexpr transaction_code_t kTxGetInterfaceVersion = FIRST_CALL_TRANSACTION + 16777214;
constexpr transaction_code_t kTxGetInterfaceHash = FIRST_CALL_TRANSACTION + 16777213;

void* OnCreate(void* args) {
    return args;
}

void OnDestroy(void* /*userData*/) {}

binder_status_t WriteOk(AParcel* out) {
    AStatus* ok = AStatus_newOk();
    binder_status_t st = AParcel_writeStatusHeader(out, ok);
    AStatus_delete(ok);
    return st;
}

binder_status_t OnTransact(AIBinder* /*binder*/, transaction_code_t code,
                           const AParcel* /*in*/, AParcel* out) {
    switch (code) {
        case kTxGetChargingEnabled:
            // Charging enabled (host Sailfish manages actual policy)
            WriteOk(out);
            AParcel_writeBool(out, true);
            return STATUS_OK;
        case kTxSetChargingEnabled:
        case kTxSetChargingDeadline:
            // No-op: never override host Sailfish charging state
            WriteOk(out);
            return STATUS_OK;
        case kTxGetSupportedMode:
            // ChargingControlSupportedMode::NONE (0)
            WriteOk(out);
            AParcel_writeInt32(out, 0);
            return STATUS_OK;
        case kTxGetInterfaceVersion:
            WriteOk(out);
            AParcel_writeInt32(out, 1);
            return STATUS_OK;
        case kTxGetInterfaceHash:
            WriteOk(out);
            AParcel_writeString(out, "notfrozen", 9);
            return STATUS_OK;
        default:
            return STATUS_UNKNOWN_TRANSACTION;
    }
}

}  // namespace

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(1);
    ABinderProcess_startThreadPool();

    AIBinder_Class* clazz = AIBinder_Class_define(kDescriptor, OnCreate, OnDestroy, OnTransact);
    if (!clazz) {
        ALOGE("Failed to define AIBinder_Class for %s", kDescriptor);
        return 1;
    }

    AIBinder* binder = AIBinder_new(clazz, nullptr);
    if (!binder) {
        ALOGE("Failed to allocate AIBinder for %s", kDescriptor);
        return 1;
    }
    AIBinder_markVintfStability(binder);

    binder_status_t st = AServiceManager_addService(binder, kInstance);
    AIBinder_decStrong(binder);
    if (st != STATUS_OK) {
        ALOGE("AServiceManager_addService(%s) failed: %d", kInstance, st);
        return 1;
    }

    ALOGI("Registered isolated '%s' VINTF AIDL stub (mode=NONE)", kInstance);
    ABinderProcess_joinThreadPool();
    return 0;
}
