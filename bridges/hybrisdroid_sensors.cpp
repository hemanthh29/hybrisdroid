/*
 * HybrisDroid ISensors@2.0 HIDL Bridge (Stage 3: isolated stub; Chapter 6: sensorfwd bridge)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers android.hardware.sensors@2.0::ISensors/default over hwbinder inside
 * the HybrisDroid container so system_server's sensorservice starts cleanly
 * without taking ownership of Sailfish OS's physical Qualcomm sensor hub (sensorfwd).
 *
 * Future (Chapter 6): feed Sailfish sensorfwd D-Bus readings (accelerometer,
 * orientation, ambient light) into the FMQ event queue here.
 */

#define LOG_TAG "hybrisdroid-sensors"

#include <android/hardware/sensors/2.0/ISensors.h>
#include <hidl/HidlTransportSupport.h>
#include <log/log.h>

using android::hardware::MQDescriptorSync;
using android::hardware::Return;
using android::hardware::Void;
using android::hardware::sensors::V1_0::Event;
using android::hardware::sensors::V1_0::OperationMode;
using android::hardware::sensors::V1_0::RateLevel;
using android::hardware::sensors::V1_0::Result;
using android::hardware::sensors::V1_0::SensorInfo;
using android::hardware::sensors::V1_0::SharedMemInfo;
using android::hardware::sensors::V2_0::ISensors;
using android::hardware::sensors::V2_0::ISensorsCallback;

namespace {

class HybrisDroidSensors final : public ISensors {
   public:
    Return<void> getSensorsList(getSensorsList_cb _hidl_cb) override {
        // Stub mode: empty list until Chapter 6 sensorfwd bridge is wired.
        _hidl_cb({});
        return Void();
    }

    Return<Result> setOperationMode(OperationMode mode) override {
        return mode == OperationMode::NORMAL ? Result::OK : Result::INVALID_OPERATION;
    }

    Return<Result> activate(int32_t /*sensorHandle*/, bool /*enabled*/) override {
        return Result::BAD_VALUE;
    }

    Return<Result> initialize(const MQDescriptorSync<Event>& /*eventQueueDescriptor*/,
                              const MQDescriptorSync<uint32_t>& /*wakeLockDescriptor*/,
                              const android::sp<ISensorsCallback>& /*sensorsCallback*/) override {
        return Result::OK;
    }

    Return<Result> batch(int32_t /*sensorHandle*/, int64_t /*samplingPeriodNs*/,
                         int64_t /*maxReportLatencyNs*/) override {
        return Result::BAD_VALUE;
    }

    Return<Result> flush(int32_t /*sensorHandle*/) override { return Result::BAD_VALUE; }

    Return<Result> injectSensorData(const Event& /*event*/) override {
        return Result::INVALID_OPERATION;
    }

    Return<void> registerDirectChannel(const SharedMemInfo& /*mem*/,
                                       registerDirectChannel_cb _hidl_cb) override {
        _hidl_cb(Result::INVALID_OPERATION, -1);
        return Void();
    }

    Return<Result> unregisterDirectChannel(int32_t /*channelHandle*/) override {
        return Result::INVALID_OPERATION;
    }

    Return<void> configDirectReport(int32_t /*sensorHandle*/, int32_t /*channelHandle*/,
                                    RateLevel /*rate*/, configDirectReport_cb _hidl_cb) override {
        _hidl_cb(Result::INVALID_OPERATION, 0);
        return Void();
    }
};

}  // namespace

int main() {
    android::hardware::configureRpcThreadpool(2, true /* callerWillJoin */);

    android::sp<ISensors> sensors = new HybrisDroidSensors();
    if (sensors->registerAsService() != android::NO_ERROR) {
        ALOGE("Failed to register android.hardware.sensors@2.0::ISensors/default");
        return 1;
    }

    ALOGI("Registered android.hardware.sensors@2.0::ISensors/default (isolated stub mode)");
    android::hardware::joinRpcThreadpool();
    return 1;
}
