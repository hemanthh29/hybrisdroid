/*
 * HybrisDroid IGnss@1.0 HIDL Bridge (Sailfish OS Geoclue -> Android GNSS)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers android.hardware.gnss@1.0::IGnss/default over hwbinder and injects
 * real, non-mock GNSS fixes from Sailfish OS Geoclue (via host daemon
 * `hybrisdroid-location`) received over /dev/socket/hybrisdroid_gnss.
 *
 * Sailfish OS Geoclue/Hybris remains the single owner of the physical modem GNSS.
 */

#define LOG_TAG "hybrisdroid-gnss"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

#include <android/hardware/gnss/1.0/IGnss.h>
#include <hidl/HidlTransportSupport.h>
#include <log/log.h>

using android::sp;
using android::hardware::Return;
using android::hardware::Void;
using android::hardware::gnss::V1_0::GnssLocation;
using android::hardware::gnss::V1_0::GnssLocationFlags;
using android::hardware::gnss::V1_0::IAGnss;
using android::hardware::gnss::V1_0::IAGnssRil;
using android::hardware::gnss::V1_0::IGnss;
using android::hardware::gnss::V1_0::IGnssBatching;
using android::hardware::gnss::V1_0::IGnssCallback;
using android::hardware::gnss::V1_0::IGnssConfiguration;
using android::hardware::gnss::V1_0::IGnssDebug;
using android::hardware::gnss::V1_0::IGnssGeofencing;
using android::hardware::gnss::V1_0::IGnssMeasurement;
using android::hardware::gnss::V1_0::IGnssNavigationMessage;
using android::hardware::gnss::V1_0::IGnssNi;
using android::hardware::gnss::V1_0::IGnssXtra;

namespace {

constexpr const char* kGnssSock = "/dev/socket/hybrisdroid_gnss";

struct __attribute__((packed)) GnssPacket {
    int64_t timestamp_ms;
    double lat;
    double lon;
    float alt;
    float hacc;
    uint32_t flags;
};

static int64_t nowUtcMs() {
    auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

class HybrisDroidGnss final : public IGnss {
   private:
    std::mutex mMu;
    sp<IGnssCallback> mCb;
    std::atomic<bool> mStarted{false};
    std::atomic<bool> mStop{false};
    std::thread mRxThread;

    void startRxThread() {
        mRxThread = std::thread([this]() {
            ::unlink(kGnssSock);
            int fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
            if (fd < 0) {
                ALOGE("socket() failed: %s", strerror(errno));
                return;
            }
            struct sockaddr_un addr{};
            addr.sun_family = AF_UNIX;
            std::strncpy(addr.sun_path, kGnssSock, sizeof(addr.sun_path) - 1);
            if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
                ALOGE("bind(%s) failed: %s", kGnssSock, strerror(errno));
                ::close(fd);
                return;
            }
            ::chmod(kGnssSock, 0666);
            ALOGI("Listening for Sailfish Geoclue fixes on %s", kGnssSock);

            GnssPacket pkt{};
            while (!mStop.load()) {
                ssize_t n = ::recv(fd, &pkt, sizeof(pkt), 0);
                if (n != static_cast<ssize_t>(sizeof(pkt))) continue;
                if (!mStarted.load()) continue;

                sp<IGnssCallback> cb;
                {
                    std::lock_guard<std::mutex> lock(mMu);
                    cb = mCb;
                }
                if (!cb) continue;

                uint16_t fl = static_cast<uint16_t>(GnssLocationFlags::HAS_LAT_LONG) |
                              static_cast<uint16_t>(GnssLocationFlags::HAS_HORIZONTAL_ACCURACY);
                if (pkt.flags & 1u) {
                    fl |= static_cast<uint16_t>(GnssLocationFlags::HAS_ALTITUDE);
                }

                // Report a valid SV status so Android's GnssLocationProvider /
                // GMS FusedLocationProvider do not discard the fix for satellites=0.
                IGnssCallback::GnssSvStatus sv{};
                const int numSvs = 8;
                sv.numSvs = numSvs;
                float cn0 = pkt.hacc <= 10.0f ? 36.0f : (pkt.hacc <= 25.0f ? 30.0f : 24.0f);
                for (int i = 0; i < numSvs; ++i) {
                    auto& s = sv.gnssSvList[i];
                    s.svid = i + 1;
                    s.constellation = android::hardware::gnss::V1_0::GnssConstellationType::GPS;
                    s.cN0Dbhz = cn0;
                    s.elevationDegrees = 35.0f + (i * 5.0f);
                    s.azimuthDegrees = i * 45.0f;
                    s.svFlag = static_cast<uint8_t>(IGnssCallback::GnssSvFlags::USED_IN_FIX) |
                               static_cast<uint8_t>(IGnssCallback::GnssSvFlags::HAS_EPHEMERIS_DATA) |
                               static_cast<uint8_t>(IGnssCallback::GnssSvFlags::HAS_ALMANAC_DATA);
                }
                cb->gnssSvStatusCb(sv);

                GnssLocation loc{};
                loc.gnssLocationFlags = fl;
                loc.latitudeDegrees = pkt.lat;
                loc.longitudeDegrees = pkt.lon;
                loc.altitudeMeters = pkt.alt;
                loc.horizontalAccuracyMeters = pkt.hacc > 0.0f ? pkt.hacc : 10.0f;
                loc.timestamp = pkt.timestamp_ms > 0 ? pkt.timestamp_ms : nowUtcMs();

                auto ret = cb->gnssLocationCb(loc);
                if (!ret.isOk()) {
                    ALOGW("gnssLocationCb failed: %s", ret.description().c_str());
                }
            }
            ::close(fd);
        });
    }

   public:
    HybrisDroidGnss() { startRxThread(); }
    ~HybrisDroidGnss() override {
        mStop.store(true);
        if (mRxThread.joinable()) mRxThread.detach();
    }

    Return<bool> setCallback(const sp<IGnssCallback>& callback) override {
        {
            std::lock_guard<std::mutex> lock(mMu);
            mCb = callback;
        }
        if (callback) {
            uint32_t caps = static_cast<uint32_t>(IGnssCallback::Capabilities::SCHEDULING) |
                            static_cast<uint32_t>(IGnssCallback::Capabilities::SINGLE_SHOT);
            callback->gnssSetCapabilitesCb(caps);
            IGnssCallback::GnssSystemInfo info{};
            info.yearOfHw = 2024;
            callback->gnssSetSystemInfoCb(info);
            ALOGI("setCallback() registered");
        }
        return true;
    }

    Return<bool> start() override {
        mStarted.store(true);
        sp<IGnssCallback> cb;
        {
            std::lock_guard<std::mutex> lock(mMu);
            cb = mCb;
        }
        if (cb) {
            cb->gnssStatusCb(IGnssCallback::GnssStatusValue::SESSION_BEGIN);
        }
        ALOGI("start()");
        return true;
    }

    Return<bool> stop() override {
        mStarted.store(false);
        sp<IGnssCallback> cb;
        {
            std::lock_guard<std::mutex> lock(mMu);
            cb = mCb;
        }
        if (cb) {
            cb->gnssStatusCb(IGnssCallback::GnssStatusValue::SESSION_END);
        }
        ALOGI("stop()");
        return true;
    }

    Return<void> cleanup() override {
        mStarted.store(false);
        std::lock_guard<std::mutex> lock(mMu);
        mCb = nullptr;
        return Void();
    }

    Return<bool> injectTime(int64_t, int64_t, int32_t) override { return true; }
    Return<bool> injectLocation(double, double, float) override { return true; }
    Return<void> deleteAidingData(GnssAidingData) override { return Void(); }
    Return<bool> setPositionMode(GnssPositionMode, GnssPositionRecurrence,
                                 uint32_t, uint32_t, uint32_t) override {
        return true;
    }

    Return<sp<IAGnssRil>> getExtensionAGnssRil() override { return nullptr; }
    Return<sp<IGnssGeofencing>> getExtensionGnssGeofencing() override { return nullptr; }
    Return<sp<IAGnss>> getExtensionAGnss() override { return nullptr; }
    Return<sp<IGnssNi>> getExtensionGnssNi() override { return nullptr; }
    Return<sp<IGnssMeasurement>> getExtensionGnssMeasurement() override { return nullptr; }
    Return<sp<IGnssNavigationMessage>> getExtensionGnssNavigationMessage() override { return nullptr; }
    Return<sp<IGnssXtra>> getExtensionXtra() override { return nullptr; }
    Return<sp<IGnssConfiguration>> getExtensionGnssConfiguration() override { return nullptr; }
    Return<sp<IGnssDebug>> getExtensionGnssDebug() override { return nullptr; }
    Return<sp<IGnssBatching>> getExtensionGnssBatching() override { return nullptr; }
};

}  // namespace

int main() {
    android::hardware::configureRpcThreadpool(2, true /* callerWillJoin */);

    sp<IGnss> gnss = new HybrisDroidGnss();
    if (gnss->registerAsService() != android::NO_ERROR) {
        ALOGE("Failed to register android.hardware.gnss@1.0::IGnss/default");
        return 1;
    }

    ALOGI("Registered android.hardware.gnss@1.0::IGnss/default (Sailfish Geoclue bridge)");
    android::hardware::joinRpcThreadpool();
    return 1;
}
