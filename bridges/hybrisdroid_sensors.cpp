/*
 * HybrisDroid ISensors@1.0 HIDL Bridge (Sailfish OS sensorfw -> Android)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers android.hardware.sensors@1.0::ISensors/default over hwbinder and
 * exposes 4 real sensors (Accelerometer, Gyroscope, Ambient Light, Proximity)
 * backed by Sailfish OS sensorfw via host daemon `hybrisdroid-sensors-feed`
 * over /dev/socket/hybrisdroid_sensors (28-byte LE datagrams).
 *
 * Sailfish sensorfw remains the single owner of the physical sensor hub.
 */

#define LOG_TAG "hybrisdroid-sensors"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include <android/hardware/sensors/1.0/ISensors.h>
#include <hidl/HidlTransportSupport.h>
#include <log/log.h>

using android::hardware::hidl_vec;
using android::hardware::Return;
using android::hardware::Void;
using android::hardware::sensors::V1_0::Event;
using android::hardware::sensors::V1_0::ISensors;
using android::hardware::sensors::V1_0::MetaDataEventType;
using android::hardware::sensors::V1_0::OperationMode;
using android::hardware::sensors::V1_0::RateLevel;
using android::hardware::sensors::V1_0::Result;
using android::hardware::sensors::V1_0::SensorFlagBits;
using android::hardware::sensors::V1_0::SensorInfo;
using android::hardware::sensors::V1_0::SensorStatus;
using android::hardware::sensors::V1_0::SensorType;
using android::hardware::sensors::V1_0::SharedMemInfo;

namespace {

constexpr const char* kSensorsSock = "/dev/socket/hybrisdroid_sensors";
constexpr const char* kActiveMaskPath = "/data/local/tmp/hybrisdroid_sensors_active";
constexpr size_t kMaxQueue = 128;

struct __attribute__((packed)) SensorPacket {
    int64_t timestamp_ns;
    int32_t sensor_type;
    float x;
    float y;
    float z;
    uint32_t flags;
};

SensorInfo makeSensor(int32_t handle, const char* name, SensorType type,
                      float maxRange, float resolution, float power, int32_t minDelayUs,
                      uint32_t flags) {
    SensorInfo s{};
    s.sensorHandle = handle;
    s.name = name;
    s.vendor = "HybrisDroid / Sailfish sensorfw";
    s.version = 1;
    s.type = type;
    s.maxRange = maxRange;
    s.resolution = resolution;
    s.power = power;
    s.minDelay = minDelayUs;
    s.maxDelay = 1000000;
    s.fifoReservedEventCount = 0;
    s.fifoMaxEventCount = 0;
    s.requiredPermission = "";
    s.flags = flags;
    return s;
}

class HybrisDroidSensors final : public ISensors {
   private:
    std::mutex mMu;
    std::condition_variable mCv;
    std::deque<Event> mQueue;
    std::atomic<bool> mActive[16]{};
    std::atomic<bool> mStop{false};
    std::thread mRxThread;

    void startRxThread() {
        mRxThread = std::thread([this]() {
            ::unlink(kSensorsSock);
            int fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
            if (fd < 0) {
                ALOGE("socket() failed: %s", strerror(errno));
                return;
            }
            struct sockaddr_un addr{};
            addr.sun_family = AF_UNIX;
            std::strncpy(addr.sun_path, kSensorsSock, sizeof(addr.sun_path) - 1);
            if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
                ALOGE("bind(%s) failed: %s", kSensorsSock, strerror(errno));
                ::close(fd);
                return;
            }
            ::chmod(kSensorsSock, 0666);
            ALOGI("Listening for Sailfish sensorfw packets on %s", kSensorsSock);

            SensorPacket pkt{};
            while (!mStop.load()) {
                ssize_t n = ::recv(fd, &pkt, sizeof(pkt), 0);
                if (n != static_cast<ssize_t>(sizeof(pkt))) continue;
                int32_t handle = pkt.sensor_type;
                if (handle < 0 || handle >= 16 || !mActive[handle].load()) continue;

                Event ev{};
                ev.timestamp = pkt.timestamp_ns;
                ev.sensorHandle = handle;
                if (handle == 1) {
                    ev.sensorType = SensorType::ACCELEROMETER;
                    ev.u.vec3.x = pkt.x;
                    ev.u.vec3.y = pkt.y;
                    ev.u.vec3.z = pkt.z;
                    ev.u.vec3.status = SensorStatus::ACCURACY_HIGH;
                } else if (handle == 2) {
                    ev.sensorType = SensorType::MAGNETIC_FIELD;
                    ev.u.vec3.x = pkt.x;
                    ev.u.vec3.y = pkt.y;
                    ev.u.vec3.z = pkt.z;
                    ev.u.vec3.status = static_cast<SensorStatus>(
                        pkt.flags <= 3 ? pkt.flags : 3);
                } else if (handle == 3) {
                    ev.sensorType = SensorType::ORIENTATION;
                    ev.u.vec3.x = pkt.x;  // azimuth (deg 0..360)
                    ev.u.vec3.y = pkt.y;  // pitch (deg -180..180)
                    ev.u.vec3.z = pkt.z;  // roll (deg -90..90)
                    ev.u.vec3.status = static_cast<SensorStatus>(
                        pkt.flags <= 3 ? pkt.flags : 3);
                } else if (handle == 4) {
                    ev.sensorType = SensorType::GYROSCOPE;
                    ev.u.vec3.x = pkt.x;
                    ev.u.vec3.y = pkt.y;
                    ev.u.vec3.z = pkt.z;
                    ev.u.vec3.status = SensorStatus::ACCURACY_HIGH;
                } else if (handle == 5) {
                    ev.sensorType = SensorType::LIGHT;
                    ev.u.scalar = pkt.x;
                } else if (handle == 8) {
                    ev.sensorType = SensorType::PROXIMITY;
                    ev.u.scalar = pkt.x;
                } else {
                    continue;
                }

                {
                    std::lock_guard<std::mutex> lock(mMu);
                    if (mQueue.size() >= kMaxQueue) mQueue.pop_front();
                    mQueue.push_back(ev);
                }
                mCv.notify_one();
            }
            ::close(fd);
        });
    }

    void writeActiveMask() {
        uint32_t mask = 0;
        for (int h = 0; h < 16; ++h) {
            if (mActive[h].load()) mask |= (1u << h);
        }
        FILE* f = std::fopen(kActiveMaskPath, "w");
        if (f) {
            std::fprintf(f, "%u\n", mask);
            std::fclose(f);
            ::chmod(kActiveMaskPath, 0644);
        }
    }

   public:
    HybrisDroidSensors() {
        writeActiveMask();
        startRxThread();
    }
    ~HybrisDroidSensors() override {
        mStop.store(true);
        mCv.notify_all();
        if (mRxThread.joinable()) mRxThread.detach();
    }

    Return<void> getSensorsList(getSensorsList_cb _hidl_cb) override {
        const uint32_t cont = static_cast<uint32_t>(SensorFlagBits::CONTINUOUS_MODE);
        const uint32_t onchg = static_cast<uint32_t>(SensorFlagBits::ON_CHANGE_MODE);
        const uint32_t wake = static_cast<uint32_t>(SensorFlagBits::WAKE_UP);
        hidl_vec<SensorInfo> list = {
            makeSensor(1, "Sailfish Accelerometer", SensorType::ACCELEROMETER, 78.4f, 0.01f, 0.25f, 10000, cont),
            makeSensor(2, "Sailfish Magnetometer", SensorType::MAGNETIC_FIELD, 2000.0f, 0.01f, 0.5f, 10000, cont),
            makeSensor(3, "Sailfish Orientation", SensorType::ORIENTATION, 360.0f, 0.1f, 0.5f, 20000, cont),
            makeSensor(4, "Sailfish Gyroscope", SensorType::GYROSCOPE, 35.0f, 0.001f, 0.5f, 10000, cont),
            makeSensor(5, "Sailfish Light", SensorType::LIGHT, 40000.0f, 1.0f, 0.1f, 100000, onchg),
            makeSensor(8, "Sailfish Proximity", SensorType::PROXIMITY, 5.0f, 1.0f, 0.1f, 100000, onchg | wake),
        };
        _hidl_cb(list);
        return Void();
    }

    Return<Result> setOperationMode(OperationMode mode) override {
        return mode == OperationMode::NORMAL ? Result::OK : Result::INVALID_OPERATION;
    }

    static bool isValidHandle(int32_t h) {
        return h == 1 || h == 2 || h == 3 || h == 4 || h == 5 || h == 8;
    }

    Return<Result> activate(int32_t sensorHandle, bool enabled) override {
        if (!isValidHandle(sensorHandle)) {
            return Result::BAD_VALUE;
        }
        mActive[sensorHandle].store(enabled);
        writeActiveMask();
        mCv.notify_all();
        return Result::OK;
    }

    Return<void> poll(int32_t maxCount, poll_cb _hidl_cb) override {
        if (maxCount <= 0) {
            _hidl_cb(Result::BAD_VALUE, {}, {});
            return Void();
        }
        std::unique_lock<std::mutex> lock(mMu);
        // Never block an hwbinder thread indefinitely: if system_server restarts
        // or sensorfw goes idle, timing out prevents exhausting the RPC pool and
        // causing SystemSensorManager.nativeCreate() Watchdog deadlocks.
        mCv.wait_for(lock, std::chrono::milliseconds(500),
                     [this]() { return !mQueue.empty() || mStop.load(); });
        size_t n = std::min(mQueue.size(), static_cast<size_t>(maxCount));
        hidl_vec<Event> out(n);
        for (size_t i = 0; i < n; ++i) {
            out[i] = mQueue.front();
            mQueue.pop_front();
        }
        lock.unlock();
        _hidl_cb(Result::OK, out, {});
        return Void();
    }

    Return<Result> batch(int32_t sensorHandle, int64_t /*samplingPeriodNs*/,
                         int64_t /*maxReportLatencyNs*/) override {
        return isValidHandle(sensorHandle) ? Result::OK : Result::BAD_VALUE;
    }

    Return<Result> flush(int32_t sensorHandle) override {
        if (!isValidHandle(sensorHandle)) {
            return Result::BAD_VALUE;
        }
        // Per ISensors@1.0 contract, every OK flush() must emit
        // META_DATA_FLUSH_COMPLETE so SensorService clears "First flush pending".
        Event ev{};
        ev.sensorType = SensorType::META_DATA;
        ev.sensorHandle = sensorHandle;
        ev.u.meta.what = MetaDataEventType::META_DATA_FLUSH_COMPLETE;
        {
            std::lock_guard<std::mutex> lock(mMu);
            if (mQueue.size() >= kMaxQueue) mQueue.pop_front();
            mQueue.push_back(ev);
        }
        mCv.notify_one();
        return Result::OK;
    }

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
    android::hardware::configureRpcThreadpool(4, true /* callerWillJoin */);

    android::sp<ISensors> sensors = new HybrisDroidSensors();
    if (sensors->registerAsService() != android::NO_ERROR) {
        ALOGE("Failed to register android.hardware.sensors@1.0::ISensors/default");
        return 1;
    }

    ALOGI("Registered android.hardware.sensors@1.0::ISensors/default (Sailfish sensorfw bridge)");
    android::hardware::joinRpcThreadpool();
    return 1;
}
