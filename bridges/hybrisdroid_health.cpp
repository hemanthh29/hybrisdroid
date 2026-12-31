/*
 * HybrisDroid Device-Independent, Non-Root IHealth (V3 AIDL) Bridge
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Replaces vendor-specific root health HALs (e.g. android.hardware.health-service.qti)
 * inside the isolated container with a read-only, non-root (user system) bridge
 * that auto-discovers standard Linux /sys/class/power_supply/ entries on any
 * Sailfish OS device. Zero writes to sysfs; host Sailfish retains exclusive
 * ownership of battery & charging policy.
 */

#define LOG_TAG "hybrisdroid-health"

#include <aidl/android/hardware/health/BatteryChargingPolicy.h>
#include <aidl/android/hardware/health/BatteryChargingState.h>
#include <aidl/android/hardware/health/BatteryHealth.h>
#include <aidl/android/hardware/health/BatteryHealthData.h>
#include <aidl/android/hardware/health/BatteryStatus.h>
#include <aidl/android/hardware/health/BnHealth.h>
#include <aidl/android/hardware/health/HealthInfo.h>
#include <aidl/android/hardware/health/IHealthInfoCallback.h>
#include <android/binder_ibinder.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <log/log.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <dirent.h>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdint.h>
#include <stdlib.h>
#include <string>
#include <thread>
#include <vector>

namespace {

using ::aidl::android::hardware::health::BatteryCapacityLevel;
using ::aidl::android::hardware::health::BatteryChargingPolicy;
using ::aidl::android::hardware::health::BatteryChargingState;
using ::aidl::android::hardware::health::BatteryHealth;
using ::aidl::android::hardware::health::BatteryHealthData;
using ::aidl::android::hardware::health::BatteryStatus;
using ::aidl::android::hardware::health::BnHealth;
using ::aidl::android::hardware::health::DiskStats;
using ::aidl::android::hardware::health::HealthInfo;
using ::aidl::android::hardware::health::IHealthInfoCallback;
using ::aidl::android::hardware::health::StorageInfo;
using ::ndk::ScopedAStatus;

constexpr const char* kPowerSupplyDir = "/sys/class/power_supply";
constexpr const char* kInstance = "android.hardware.health.IHealth/default";

std::string readTrimmed(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) return "";
    std::string line;
    if (!std::getline(ifs, line)) return "";
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r' || line.back() == ' ')) {
        line.pop_back();
    }
    return line;
}

bool readInt64(const std::string& path, int64_t* out) {
    std::string s = readTrimmed(path);
    if (s.empty()) return false;
    char* end = nullptr;
    long long v = strtoll(s.c_str(), &end, 10);
    if (end == s.c_str()) return false;
    *out = static_cast<int64_t>(v);
    return true;
}

BatteryStatus parseStatus(const std::string& s) {
    if (s == "Charging") return BatteryStatus::CHARGING;
    if (s == "Discharging") return BatteryStatus::DISCHARGING;
    if (s == "Not charging") return BatteryStatus::NOT_CHARGING;
    if (s == "Full") return BatteryStatus::FULL;
    return BatteryStatus::UNKNOWN;
}

BatteryHealth parseHealth(const std::string& s) {
    if (s == "Good") return BatteryHealth::GOOD;
    if (s == "Overheat") return BatteryHealth::OVERHEAT;
    if (s == "Dead") return BatteryHealth::DEAD;
    if (s == "Over voltage") return BatteryHealth::OVER_VOLTAGE;
    if (s == "Unspecified failure") return BatteryHealth::UNSPECIFIED_FAILURE;
    if (s == "Cold") return BatteryHealth::COLD;
    return BatteryHealth::GOOD;
}

struct PowerSupplyNodes {
    std::string battery;
    std::vector<std::string> ac;
    std::vector<std::string> usb;
    std::vector<std::string> wireless;
    std::vector<std::string> dock;
};

PowerSupplyNodes discoverPowerSupplies() {
    PowerSupplyNodes nodes;
    DIR* dir = opendir(kPowerSupplyDir);
    if (!dir) return nodes;

    struct dirent* ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        if (ent->d_name[0] == '.') continue;
        std::string base = std::string(kPowerSupplyDir) + "/" + ent->d_name;
        std::string type = readTrimmed(base + "/type");
        if (type == "Battery") {
            if (nodes.battery.empty()) nodes.battery = base;
        } else if (type == "Mains") {
            nodes.ac.push_back(base);
        } else if (type == "USB" || type == "USB_DCP" || type == "USB_CDP" || type == "USB_PD") {
            nodes.usb.push_back(base);
        } else if (type == "Wireless") {
            nodes.wireless.push_back(base);
        } else if (type == "Dock") {
            nodes.dock.push_back(base);
        } else {
            // Some kernels expose "usb" with type="Unknown"
            std::string name(ent->d_name);
            if (name == "usb" || name == "USB") nodes.usb.push_back(base);
            else if (name == "ac" || name == "AC") nodes.ac.push_back(base);
        }
    }
    closedir(dir);
    return nodes;
}

bool anyOnline(const std::vector<std::string>& paths) {
    for (const auto& p : paths) {
        int64_t v = 0;
        if (readInt64(p + "/online", &v) && v > 0) return true;
    }
    return false;
}

bool sameKeyFields(const HealthInfo& a, const HealthInfo& b) {
    return a.chargerAcOnline == b.chargerAcOnline &&
           a.chargerUsbOnline == b.chargerUsbOnline &&
           a.chargerWirelessOnline == b.chargerWirelessOnline &&
           a.batteryStatus == b.batteryStatus &&
           a.batteryHealth == b.batteryHealth &&
           a.batteryPresent == b.batteryPresent &&
           a.batteryLevel == b.batteryLevel &&
           (abs(a.batteryVoltageMillivolts - b.batteryVoltageMillivolts) < 25) &&
           (abs(a.batteryTemperatureTenthsCelsius - b.batteryTemperatureTenthsCelsius) < 5);
}

class HybrisDroidHealth : public BnHealth {
public:
    HybrisDroidHealth() : nodes_(discoverPowerSupplies()) {
        ALOGI("Discovered battery=%s ac=%zu usb=%zu wireless=%zu (read-only, non-root)",
              nodes_.battery.empty() ? "<none>" : nodes_.battery.c_str(),
              nodes_.ac.size(), nodes_.usb.size(), nodes_.wireless.size());
        running_ = true;
        poll_thread_ = std::thread([this]() { pollLoop(); });
    }

    ~HybrisDroidHealth() override {
        {
            std::lock_guard<std::mutex> lk(mu_);
            running_ = false;
        }
        cv_.notify_all();
        if (poll_thread_.joinable()) poll_thread_.join();
    }

    ScopedAStatus registerCallback(const std::shared_ptr<IHealthInfoCallback>& cb) override {
        if (!cb) return ScopedAStatus::fromExceptionCode(EX_NULL_POINTER);
        HealthInfo info = readHealthInfo();
        {
            std::lock_guard<std::mutex> lk(mu_);
            callbacks_.push_back(cb);
            last_info_ = info;
            has_last_ = true;
        }
        cb->healthInfoChanged(info);
        return ScopedAStatus::ok();
    }

    ScopedAStatus unregisterCallback(const std::shared_ptr<IHealthInfoCallback>& cb) override {
        if (!cb) return ScopedAStatus::fromExceptionCode(EX_NULL_POINTER);
        std::lock_guard<std::mutex> lk(mu_);
        AIBinder* target = cb->asBinder().get();
        callbacks_.erase(
            std::remove_if(callbacks_.begin(), callbacks_.end(),
                           [target](const std::shared_ptr<IHealthInfoCallback>& c) {
                               return !c || c->asBinder().get() == target;
                           }),
            callbacks_.end());
        return ScopedAStatus::ok();
    }

    ScopedAStatus update() override {
        HealthInfo info = readHealthInfo();
        notifyAll(info, true);
        return ScopedAStatus::ok();
    }

    ScopedAStatus getChargeCounterUah(int32_t* out) override {
        *out = readHealthInfo().batteryChargeCounterUah;
        return ScopedAStatus::ok();
    }

    ScopedAStatus getCurrentNowMicroamps(int32_t* out) override {
        *out = readHealthInfo().batteryCurrentMicroamps;
        return ScopedAStatus::ok();
    }

    ScopedAStatus getCurrentAverageMicroamps(int32_t* out) override {
        *out = readHealthInfo().batteryCurrentAverageMicroamps;
        return ScopedAStatus::ok();
    }

    ScopedAStatus getCapacity(int32_t* out) override {
        *out = readHealthInfo().batteryLevel;
        return ScopedAStatus::ok();
    }

    ScopedAStatus getEnergyCounterNwh(int64_t* out) override {
        *out = 0;
        if (!nodes_.battery.empty()) {
            int64_t v = 0;
            if (readInt64(nodes_.battery + "/energy_now", &v)) {
                *out = v * 1000LL;
                return ScopedAStatus::ok();
            }
        }
        return ScopedAStatus::fromServiceSpecificError(STATUS_UNKNOWN);
    }

    ScopedAStatus getChargeStatus(BatteryStatus* out) override {
        *out = readHealthInfo().batteryStatus;
        return ScopedAStatus::ok();
    }

    ScopedAStatus getStorageInfo(std::vector<StorageInfo>* out) override {
        out->clear();
        return ScopedAStatus::ok();
    }

    ScopedAStatus getDiskStats(std::vector<DiskStats>* out) override {
        out->clear();
        return ScopedAStatus::ok();
    }

    ScopedAStatus getHealthInfo(HealthInfo* out) override {
        *out = readHealthInfo();
        return ScopedAStatus::ok();
    }

    ScopedAStatus setChargingPolicy(BatteryChargingPolicy /*in_value*/) override {
        // Read-only: Sailfish OS owns charging policy exclusively.
        return ScopedAStatus::ok();
    }

    ScopedAStatus getChargingPolicy(BatteryChargingPolicy* out) override {
        *out = BatteryChargingPolicy::DEFAULT;
        return ScopedAStatus::ok();
    }

    ScopedAStatus getBatteryHealthData(BatteryHealthData* /*out*/) override {
        return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }

private:
    HealthInfo readHealthInfo() {
        HealthInfo info{};
        info.chargerAcOnline = anyOnline(nodes_.ac);
        info.chargerUsbOnline = anyOnline(nodes_.usb);
        info.chargerWirelessOnline = anyOnline(nodes_.wireless);
        info.chargerDockOnline = anyOnline(nodes_.dock);
        info.batteryPresent = true;
        info.batteryStatus = BatteryStatus::DISCHARGING;
        info.batteryHealth = BatteryHealth::GOOD;
        info.batteryLevel = 100;
        info.batteryVoltageMillivolts = 4000;
        info.batteryTemperatureTenthsCelsius = 250;
        info.batteryTechnology = "Li-ion";
        info.batteryChargeTimeToFullNowSeconds =
            HealthInfo::BATTERY_CHARGE_TIME_TO_FULL_NOW_SECONDS_UNSUPPORTED;
        info.batteryCapacityLevel = BatteryCapacityLevel::NORMAL;
        info.chargingState = BatteryChargingState::INVALID;
        info.chargingPolicy = BatteryChargingPolicy::DEFAULT;

        if (nodes_.battery.empty()) {
            return info;
        }
        const std::string& b = nodes_.battery;
        int64_t val = 0;
        if (readInt64(b + "/present", &val)) {
            info.batteryPresent = (val != 0);
        }
        if (readInt64(b + "/capacity", &val)) {
            info.batteryLevel = static_cast<int32_t>(std::max<int64_t>(0, std::min<int64_t>(100, val)));
        }
        std::string st = readTrimmed(b + "/status");
        if (!st.empty()) {
            info.batteryStatus = parseStatus(st);
        }
        std::string hl = readTrimmed(b + "/health");
        if (!hl.empty()) {
            info.batteryHealth = parseHealth(hl);
        }
        if (readInt64(b + "/voltage_now", &val) && val > 0) {
            info.batteryVoltageMillivolts =
                static_cast<int32_t>(val > 20000 ? (val / 1000) : val);
        }
        if (readInt64(b + "/temp", &val)) {
            info.batteryTemperatureTenthsCelsius = static_cast<int32_t>(val);
        }
        if (readInt64(b + "/current_now", &val)) {
            // Some vendor kernels expose mA instead of uA (abs < 20000)
            info.batteryCurrentMicroamps =
                static_cast<int32_t>(llabs(val) < 20000 ? (val * 1000) : val);
        }
        if (readInt64(b + "/current_avg", &val)) {
            info.batteryCurrentAverageMicroamps =
                static_cast<int32_t>(llabs(val) < 20000 ? (val * 1000) : val);
        }
        if (readInt64(b + "/charge_counter", &val)) {
            info.batteryChargeCounterUah = static_cast<int32_t>(val);
        }
        if (readInt64(b + "/charge_full", &val)) {
            info.batteryFullChargeUah = static_cast<int32_t>(val);
        }
        if (readInt64(b + "/charge_full_design", &val)) {
            info.batteryFullChargeDesignCapacityUah = static_cast<int32_t>(val);
        }
        if (readInt64(b + "/cycle_count", &val)) {
            info.batteryCycleCount = static_cast<int32_t>(val);
        }
        std::string tech = readTrimmed(b + "/technology");
        if (!tech.empty()) {
            info.batteryTechnology = tech;
        }
        return info;
    }

    void notifyAll(const HealthInfo& info, bool force) {
        std::vector<std::shared_ptr<IHealthInfoCallback>> targets;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!force && has_last_ && sameKeyFields(last_info_, info)) {
                return;
            }
            last_info_ = info;
            has_last_ = true;
            targets = callbacks_;
        }
        std::vector<AIBinder*> dead;
        for (const auto& cb : targets) {
            if (!cb) continue;
            ScopedAStatus s = cb->healthInfoChanged(info);
            if (!s.isOk()) {
                dead.push_back(cb->asBinder().get());
            }
        }
        if (!dead.empty()) {
            std::lock_guard<std::mutex> lk(mu_);
            callbacks_.erase(
                std::remove_if(callbacks_.begin(), callbacks_.end(),
                               [&dead](const std::shared_ptr<IHealthInfoCallback>& c) {
                                   if (!c) return true;
                                   AIBinder* b = c->asBinder().get();
                                   return std::find(dead.begin(), dead.end(), b) != dead.end();
                               }),
                callbacks_.end());
        }
    }

    void pollLoop() {
        std::unique_lock<std::mutex> lk(mu_);
        while (running_) {
            cv_.wait_for(lk, std::chrono::seconds(15), [this]() { return !running_; });
            if (!running_) break;
            if (callbacks_.empty()) continue;
            lk.unlock();
            notifyAll(readHealthInfo(), false);
            lk.lock();
        }
    }

    PowerSupplyNodes nodes_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::vector<std::shared_ptr<IHealthInfoCallback>> callbacks_;
    HealthInfo last_info_{};
    bool has_last_ = false;
    std::atomic<bool> running_{false};
    std::thread poll_thread_;
};

}  // namespace

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(1);
    ABinderProcess_startThreadPool();

    auto svc = ::ndk::SharedRefBase::make<HybrisDroidHealth>();
    binder_status_t st = AServiceManager_addService(svc->asBinder().get(), kInstance);
    if (st != STATUS_OK) {
        ALOGE("AServiceManager_addService(%s) failed: %d", kInstance, st);
        return 1;
    }

    ALOGI("Registered read-only non-root '%s' V3 AIDL bridge", kInstance);
    ABinderProcess_joinThreadPool();
    return 0;
}
