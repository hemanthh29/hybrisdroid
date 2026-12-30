/*
 * HybrisDroid wifinl80211 (wificond) AIDL Bridge
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers Android 14's `wifinl80211` binder service backed by the live
 * read-only Sailfish wpa_supplicant snapshot at:
 *   /data/local/tmp/hybrisdroid_wifi.json
 *
 * Never touches Sailfish's real wlan0 interface or wpa_supplicant.
 */

#define LOG_TAG "hybrisdroid-wifinl80211"

#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <time.h>
#include <vector>

#include <android/net/wifi/nl80211/BnClientInterface.h>
#include <android/net/wifi/nl80211/BnWifiScannerImpl.h>
#include <android/net/wifi/nl80211/BnWificond.h>
#include <android/net/wifi/nl80211/IScanEvent.h>
#include <binder/IPCThreadState.h>
#include <binder/IServiceManager.h>
#include <binder/ProcessState.h>
#include <binder/Status.h>
#include <log/log.h>
#include <wificond/scanning/scan_result.h>

namespace {

using android::IBinder;
using android::ProcessState;
using android::IPCThreadState;
using android::String16;
using android::String8;
using android::sp;
using android::binder::Status;
using android::net::wifi::nl80211::BnClientInterface;
using android::net::wifi::nl80211::BnWifiScannerImpl;
using android::net::wifi::nl80211::BnWificond;
using android::net::wifi::nl80211::DeviceWiphyCapabilities;
using android::net::wifi::nl80211::IApInterface;
using android::net::wifi::nl80211::IClientInterface;
using android::net::wifi::nl80211::IInterfaceEventCallback;
using android::net::wifi::nl80211::IPnoScanEvent;
using android::net::wifi::nl80211::IScanEvent;
using android::net::wifi::nl80211::ISendMgmtFrameEvent;
using android::net::wifi::nl80211::IWifiScannerImpl;
using android::net::wifi::nl80211::IWificondEventCallback;
using android::net::wifi::nl80211::NativeScanResult;
using android::net::wifi::nl80211::PnoSettings;
using android::net::wifi::nl80211::SingleScanSettings;

constexpr const char* kScanJsonPath = "/data/local/tmp/hybrisdroid_wifi.json";

static bool parseMac(const std::string& s, std::array<uint8_t, ETH_ALEN>& out) {
    unsigned int b[6] = {0};
    if (sscanf(s.c_str(), "%02x:%02x:%02x:%02x:%02x:%02x",
               &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) {
        return false;
    }
    for (int i = 0; i < 6; i++) out[i] = static_cast<uint8_t>(b[i]);
    return true;
}

static std::string jsonExtractStr(const std::string& obj, const std::string& key) {
    std::string pat = "\"" + key + "\":\"";
    size_t pos = obj.find(pat);
    if (pos == std::string::npos) return "";
    pos += pat.size();
    std::string res;
    while (pos < obj.size() && obj[pos] != '"') {
        if (obj[pos] == '\\' && pos + 1 < obj.size()) {
            pos++;
        }
        res.push_back(obj[pos++]);
    }
    return res;
}

static int jsonExtractInt(const std::string& obj, const std::string& key, int def = 0) {
    std::string pat = "\"" + key + "\":";
    size_t pos = obj.find(pat);
    if (pos == std::string::npos) return def;
    pos += pat.size();
    return atoi(obj.c_str() + pos);
}

static std::vector<NativeScanResult> loadScanResults(std::string* outConnBssid = nullptr) {
    std::vector<NativeScanResult> out;
    std::ifstream ifs(kScanJsonPath);
    if (!ifs.is_open()) return out;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    std::string json = ss.str();

    std::string connBssid;
    size_t cpos = json.find("\"connected\":{");
    if (cpos != std::string::npos) {
        size_t cend = json.find('}', cpos);
        if (cend != std::string::npos) {
            connBssid = jsonExtractStr(json.substr(cpos, cend - cpos + 1), "bssid");
        }
    }
    if (outConnBssid) *outConnBssid = connBssid;

    size_t npos = json.find("\"networks\":[");
    if (npos == std::string::npos) return out;
    size_t cur = json.find('{', npos);
    while (cur != std::string::npos) {
        size_t end = json.find('}', cur);
        if (end == std::string::npos) break;
        std::string item = json.substr(cur, end - cur + 1);
        cur = json.find('{', end + 1);

        std::string bssid_str = jsonExtractStr(item, "bssid");
        std::array<uint8_t, ETH_ALEN> mac{};
        if (!parseMac(bssid_str, mac)) continue;

        NativeScanResult r;
        r.bssid = mac;
        std::string ssid = jsonExtractStr(item, "ssid");
        r.ssid.assign(ssid.begin(), ssid.end());
        r.frequency = static_cast<uint32_t>(jsonExtractInt(item, "freq", 2412));
        int rssi_dbm = jsonExtractInt(item, "rssi", -80);
        r.signal_mbm = rssi_dbm * 100;
        struct timespec ts{};
        clock_gettime(CLOCK_BOOTTIME, &ts);
        r.tsf = static_cast<uint64_t>(ts.tv_sec) * 1000000ULL +
                static_cast<uint64_t>(ts.tv_nsec) / 1000ULL;
        std::string flags = jsonExtractStr(item, "flags");
        r.capability = 0x0401;  // ESS | Short Slot Time
        if (flags.find("WPA") != std::string::npos || flags.find("WEP") != std::string::npos) {
            r.capability |= 0x0010;  // Privacy
        }
        r.associated = (!connBssid.empty() && bssid_str == connBssid);
        // Minimal SSID information element (tag 0, len, bytes)
        r.info_element.push_back(0);
        r.info_element.push_back(static_cast<uint8_t>(r.ssid.size() > 32 ? 32 : r.ssid.size()));
        for (size_t i = 0; i < r.ssid.size() && i < 32; i++) {
            r.info_element.push_back(r.ssid[i]);
        }
        out.push_back(std::move(r));
    }
    return out;
}

class HdWifiScannerImpl : public BnWifiScannerImpl {
   public:
    Status getScanResults(std::vector<NativeScanResult>* out_results) override {
        *out_results = loadScanResults();
        ALOGI("getScanResults -> %zu APs from %s", out_results->size(), kScanJsonPath);
        return Status::ok();
    }

    Status getPnoScanResults(std::vector<NativeScanResult>* out_results) override {
        out_results->clear();
        return Status::ok();
    }

    Status getMaxSsidsPerScan(int32_t* out_max) override {
        *out_max = 16;
        return Status::ok();
    }

    Status scan(const SingleScanSettings&, bool* out_ok) override {
        *out_ok = true;
        scheduleScanReady();
        return Status::ok();
    }

    Status scanRequest(const SingleScanSettings&, int32_t* out_status) override {
        *out_status = IWifiScannerImpl::SCAN_STATUS_SUCCESS;
        scheduleScanReady();
        return Status::ok();
    }

    void scheduleScanReady() {
        sp<IScanEvent> cb;
        {
            std::lock_guard<std::mutex> lock(mMu);
            cb = mScanEvent;
        }
        if (!cb) return;
        std::thread([cb]() {
            usleep(50000);
            cb->OnScanResultReady();
        }).detach();
    }

    Status subscribeScanEvents(const sp<IScanEvent>& handler) override {
        std::lock_guard<std::mutex> lock(mMu);
        mScanEvent = handler;
        return Status::ok();
    }

    Status unsubscribeScanEvents() override {
        std::lock_guard<std::mutex> lock(mMu);
        mScanEvent = nullptr;
        return Status::ok();
    }

    Status subscribePnoScanEvents(const sp<IPnoScanEvent>& handler) override {
        std::lock_guard<std::mutex> lock(mMu);
        mPnoEvent = handler;
        return Status::ok();
    }

    Status unsubscribePnoScanEvents() override {
        std::lock_guard<std::mutex> lock(mMu);
        mPnoEvent = nullptr;
        return Status::ok();
    }

    Status startPnoScan(const PnoSettings&, bool* out_ok) override {
        *out_ok = true;
        return Status::ok();
    }

    Status stopPnoScan(bool* out_ok) override {
        *out_ok = true;
        return Status::ok();
    }

    Status abortScan() override { return Status::ok(); }

   private:
    std::mutex mMu;
    sp<IScanEvent> mScanEvent;
    sp<IPnoScanEvent> mPnoEvent;
};

class HdClientInterface : public BnClientInterface {
   public:
    explicit HdClientInterface(std::string name)
        : mName(std::move(name)), mScanner(new HdWifiScannerImpl()) {}

    Status getPacketCounters(std::vector<int32_t>* out) override {
        *out = {0, 0};
        return Status::ok();
    }

    Status signalPoll(std::vector<int32_t>* out) override {
        std::string connBssid;
        auto res = loadScanResults(&connBssid);
        for (const auto& r : res) {
            if (r.associated) {
                *out = {r.signal_mbm / 100, 150, static_cast<int32_t>(r.frequency), 150};
                return Status::ok();
            }
        }
        out->clear();
        return Status::ok();
    }

    Status getMacAddress(std::vector<uint8_t>* out) override {
        *out = {0x02, 0x48, 0x79, 0x62, 0x72, 0x01};
        return Status::ok();
    }

    Status getInterfaceName(std::string* out) override {
        *out = mName;
        return Status::ok();
    }

    Status getWifiScannerImpl(sp<IWifiScannerImpl>* out) override {
        *out = mScanner;
        return Status::ok();
    }

    Status SendMgmtFrame(const std::vector<uint8_t>&,
                         const sp<ISendMgmtFrameEvent>& cb, int32_t) override {
        if (cb) cb->OnFailure(ISendMgmtFrameEvent::SEND_MGMT_FRAME_ERROR_UNKNOWN);
        return Status::ok();
    }

   private:
    std::string mName;
    sp<HdWifiScannerImpl> mScanner;
};

class HdWificond : public BnWificond {
   public:
    Status createApInterface(const std::string&, sp<IApInterface>* out) override {
        *out = nullptr;
        return Status::ok();
    }

    Status createClientInterface(const std::string& iface_name,
                                 sp<IClientInterface>* out) override {
        std::lock_guard<std::mutex> lock(mMu);
        mClient = new HdClientInterface(iface_name.empty() ? "wlan0" : iface_name);
        *out = mClient;
        ALOGI("createClientInterface(%s)", iface_name.c_str());
        return Status::ok();
    }

    Status tearDownApInterface(const std::string&, bool* out) override {
        *out = true;
        return Status::ok();
    }

    Status tearDownClientInterface(const std::string&, bool* out) override {
        std::lock_guard<std::mutex> lock(mMu);
        mClient = nullptr;
        *out = true;
        return Status::ok();
    }

    Status tearDownInterfaces() override {
        std::lock_guard<std::mutex> lock(mMu);
        mClient = nullptr;
        return Status::ok();
    }

    Status GetClientInterfaces(std::vector<sp<IBinder>>* out) override {
        std::lock_guard<std::mutex> lock(mMu);
        out->clear();
        if (mClient) out->push_back(mClient->asBinder(mClient));
        return Status::ok();
    }

    Status GetApInterfaces(std::vector<sp<IBinder>>* out) override {
        out->clear();
        return Status::ok();
    }

    Status getAvailable2gChannels(std::optional<std::vector<int32_t>>* out) override {
        *out = std::vector<int32_t>{
            2412, 2417, 2422, 2427, 2432, 2437, 2442, 2447, 2452, 2457, 2462, 2467, 2472
        };
        return Status::ok();
    }

    Status getAvailable5gNonDFSChannels(std::optional<std::vector<int32_t>>* out) override {
        *out = std::vector<int32_t>{5180, 5200, 5220, 5240, 5745, 5765, 5785, 5805};
        return Status::ok();
    }

    Status getAvailableDFSChannels(std::optional<std::vector<int32_t>>* out) override {
        *out = std::vector<int32_t>{};
        return Status::ok();
    }

    Status getAvailable6gChannels(std::optional<std::vector<int32_t>>* out) override {
        *out = std::vector<int32_t>{};
        return Status::ok();
    }

    Status getAvailable60gChannels(std::optional<std::vector<int32_t>>* out) override {
        *out = std::vector<int32_t>{};
        return Status::ok();
    }

    Status RegisterCallback(const sp<IInterfaceEventCallback>&) override { return Status::ok(); }
    Status UnregisterCallback(const sp<IInterfaceEventCallback>&) override { return Status::ok(); }
    Status registerWificondEventCallback(const sp<IWificondEventCallback>&) override { return Status::ok(); }
    Status unregisterWificondEventCallback(const sp<IWificondEventCallback>&) override { return Status::ok(); }

    Status getDeviceWiphyCapabilities(const std::string&,
                                      std::optional<DeviceWiphyCapabilities>* out) override {
        DeviceWiphyCapabilities caps;
        *out = caps;
        return Status::ok();
    }

    Status notifyCountryCodeChanged() override { return Status::ok(); }

   private:
    std::mutex mMu;
    sp<HdClientInterface> mClient;
};

}  // namespace

int main() {
    sp<ProcessState> ps(ProcessState::self());
    ps->setThreadPoolMaxThreadCount(4);
    ps->startThreadPool();

    sp<HdWificond> svc(new HdWificond());
    auto sm = android::defaultServiceManager();
    if (!sm) {
        ALOGE("Failed to get ServiceManager");
        return 1;
    }
    android::status_t st = sm->addService(String16("wifinl80211"), svc);
    if (st != android::OK) {
        ALOGE("addService(wifinl80211) failed: %d", st);
        return 1;
    }
    ALOGI("HybrisDroid wifinl80211 registered (reading %s)", kScanJsonPath);
    IPCThreadState::self()->joinThreadPool();
    return 0;
}
