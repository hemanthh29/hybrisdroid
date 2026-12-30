/*
 * HybrisDroid android.hardware.wifi.supplicant.ISupplicant/default AIDL Stub (v3)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Lets Android 14's WifiClientModeManager finish entering active STA mode on
 * virtual "wlan0" so WifiManager/WifiScanner serve real Sailfish scan results
 * from hybrisdroid-wifinl80211 (/data/local/tmp/hybrisdroid_wifi.json).
 */

#define LOG_TAG "hybrisdroid-supplicant"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <aidl/android/hardware/wifi/supplicant/BnSupplicant.h>
#include <aidl/android/hardware/wifi/supplicant/BnSupplicantStaIface.h>
#include <aidl/android/hardware/wifi/supplicant/DebugLevel.h>
#include <aidl/android/hardware/wifi/supplicant/ISupplicantStaIfaceCallback.h>
#include <aidl/android/hardware/wifi/supplicant/IfaceInfo.h>
#include <aidl/android/hardware/wifi/supplicant/IfaceType.h>
#include <aidl/android/hardware/wifi/supplicant/KeyMgmtMask.h>
#include <aidl/android/hardware/wifi/supplicant/SignalPollResult.h>
#include <aidl/android/hardware/wifi/supplicant/StaIfaceCallbackState.h>
#include <aidl/android/hardware/wifi/supplicant/StaIfaceReasonCode.h>
#include <aidl/android/hardware/wifi/supplicant/SupplicantStateChangeData.h>
#include <aidl/android/hardware/wifi/supplicant/SupplicantStatusCode.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <log/log.h>

namespace {

using ::aidl::android::hardware::wifi::supplicant::BnSupplicant;
using ::aidl::android::hardware::wifi::supplicant::BnSupplicantStaIface;
using ::aidl::android::hardware::wifi::supplicant::DebugLevel;
using ::aidl::android::hardware::wifi::supplicant::ISupplicantStaIfaceCallback;
using ::aidl::android::hardware::wifi::supplicant::IfaceInfo;
using ::aidl::android::hardware::wifi::supplicant::IfaceType;
using ::aidl::android::hardware::wifi::supplicant::KeyMgmtMask;
using ::aidl::android::hardware::wifi::supplicant::SignalPollResult;
using ::aidl::android::hardware::wifi::supplicant::StaIfaceCallbackState;
using ::aidl::android::hardware::wifi::supplicant::StaIfaceReasonCode;
using ::aidl::android::hardware::wifi::supplicant::SupplicantStateChangeData;
using ::aidl::android::hardware::wifi::supplicant::SupplicantStatusCode;
using ::ndk::ScopedAStatus;

static constexpr const char* kWifiJsonPath = "/data/local/tmp/hybrisdroid_wifi.json";

struct SailfishWifiConn {
    bool connected = false;
    std::string ssid;
    std::string bssidStr;
    std::array<uint8_t, 6> bssid = {{}};
    int32_t freqMhz = 0;
    int32_t rssiDbm = -55;
};

static std::string jsonExtractString(const std::string& s, const std::string& key, size_t startPos = 0) {
    std::string pat = "\"" + key + "\":\"";
    size_t p = s.find(pat, startPos);
    if (p == std::string::npos) return "";
    p += pat.size();
    std::string out;
    while (p < s.size() && s[p] != '"') {
        if (s[p] == '\\' && p + 1 < s.size()) {
            out.push_back(s[p + 1]);
            p += 2;
        } else {
            out.push_back(s[p++]);
        }
    }
    return out;
}

static int32_t jsonExtractInt(const std::string& s, const std::string& key, size_t startPos = 0, int32_t defVal = 0) {
    std::string pat = "\"" + key + "\":";
    size_t p = s.find(pat, startPos);
    if (p == std::string::npos) return defVal;
    p += pat.size();
    return static_cast<int32_t>(std::strtol(s.c_str() + p, nullptr, 10));
}

static bool parseMac(const std::string& mac, std::array<uint8_t, 6>& out) {
    unsigned int b[6] = {};
    if (std::sscanf(mac.c_str(), "%2x:%2x:%2x:%2x:%2x:%2x",
                    &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) {
        return false;
    }
    for (int i = 0; i < 6; ++i) out[i] = static_cast<uint8_t>(b[i]);
    return true;
}

static SailfishWifiConn readSailfishWifiConn() {
    SailfishWifiConn res;
    std::ifstream f(kWifiJsonPath);
    if (!f) return res;
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string data = ss.str();
    if (data.empty()) return res;

    size_t connPos = data.find("\"connected\":{");
    if (connPos == std::string::npos) return res;
    size_t connEnd = data.find('}', connPos);
    if (connEnd == std::string::npos) return res;
    std::string connObj = data.substr(connPos, connEnd - connPos + 1);

    std::string state = jsonExtractString(connObj, "wpa_state");
    if (state != "COMPLETED") return res;
    res.ssid = jsonExtractString(connObj, "ssid");
    res.bssidStr = jsonExtractString(connObj, "bssid");
    if (res.ssid.empty() || !parseMac(res.bssidStr, res.bssid)) return res;
    res.freqMhz = jsonExtractInt(connObj, "freq", 0, 0);
    res.connected = true;

    // Look up live RSSI for connected BSSID in networks[]
    size_t bpos = data.find("\"bssid\":\"" + res.bssidStr + "\"", connEnd);
    if (bpos != std::string::npos) {
        size_t objEnd = data.find('}', bpos);
        if (objEnd != std::string::npos) {
            std::string netObj = data.substr(bpos, objEnd - bpos + 1);
            res.rssiDbm = jsonExtractInt(netObj, "rssi", 0, res.rssiDbm);
        }
    }
    return res;
}

static ScopedAStatus unsupported() {
    return ScopedAStatus::fromServiceSpecificError(
        static_cast<int32_t>(SupplicantStatusCode::FAILURE_UNSUPPORTED));
}

class HdSupplicantStaIface : public BnSupplicantStaIface {
   private:
    std::mutex mMu;
    std::shared_ptr<ISupplicantStaIfaceCallback> mCb;
    std::atomic<bool> mRunning{false};
    std::thread mPollThread;
    bool mLastConnected = false;
    std::string mLastSsid;
    std::string mLastBssidStr;
    std::array<uint8_t, 6> mLastBssid = {{}};
    int32_t mLastFreq = 0;
    int32_t mLastRssi = -55;

    void emitState(const std::shared_ptr<ISupplicantStaIfaceCallback>& cb,
                   StaIfaceCallbackState st,
                   const SailfishWifiConn& conn) {
        if (!cb) return;
        SupplicantStateChangeData d;
        d.newState = st;
        d.id = 0;
        d.ssid.assign(conn.ssid.begin(), conn.ssid.end());
        d.bssid = conn.bssid;
        d.keyMgmtMask = KeyMgmtMask::WPA_PSK;
        d.frequencyMhz = conn.freqMhz;
        d.filsHlpSent = false;
        cb->onSupplicantStateChanged(d);
    }

    void pollLoop() {
        // Let WifiService finish bringing ClientModeImpl into DisconnectedState first.
        std::this_thread::sleep_for(std::chrono::seconds(2));
        while (mRunning.load()) {
            SailfishWifiConn conn = readSailfishWifiConn();
            std::shared_ptr<ISupplicantStaIfaceCallback> cb;
            bool changed = false;
            bool becameConnected = false;
            bool becameDisconnected = false;
            std::array<uint8_t, 6> prevBssid = {{}};
            {
                std::lock_guard<std::mutex> lk(mMu);
                cb = mCb;
                prevBssid = mLastBssid;
                if (conn.connected && (!mLastConnected || conn.ssid != mLastSsid || conn.bssidStr != mLastBssidStr)) {
                    changed = true;
                    becameConnected = true;
                } else if (!conn.connected && mLastConnected) {
                    changed = true;
                    becameDisconnected = true;
                }
                if (conn.connected) {
                    mLastConnected = true;
                    mLastSsid = conn.ssid;
                    mLastBssidStr = conn.bssidStr;
                    mLastBssid = conn.bssid;
                    mLastFreq = conn.freqMhz;
                    mLastRssi = conn.rssiDbm;
                } else {
                    mLastConnected = false;
                    mLastSsid.clear();
                    mLastBssidStr.clear();
                }
            }
            if (cb && changed) {
                if (becameConnected) {
                    ALOGI("reporting connected ssid=%s bssid=%s freq=%d rssi=%d",
                          conn.ssid.c_str(), conn.bssidStr.c_str(), conn.freqMhz, conn.rssiDbm);
                    emitState(cb, StaIfaceCallbackState::ASSOCIATED, conn);
                    emitState(cb, StaIfaceCallbackState::COMPLETED, conn);
                } else if (becameDisconnected) {
                    ALOGI("reporting disconnected");
                    std::vector<uint8_t> bvec(prevBssid.begin(), prevBssid.end());
                    SailfishWifiConn empty;
                    emitState(cb, StaIfaceCallbackState::DISCONNECTED, empty);
                    cb->onDisconnected(bvec, false, StaIfaceReasonCode::DEAUTH_LEAVING);
                }
            }
            std::this_thread::sleep_for(std::chrono::seconds(2));
        }
    }

   public:
    ~HdSupplicantStaIface() override {
        mRunning.store(false);
        if (mPollThread.joinable()) mPollThread.join();
    }
    ::ndk::ScopedAStatus addDppPeerUri(const std::string& in_uri, int32_t* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus addExtRadioWork(const std::string& in_name, int32_t in_freqInMhz, int32_t in_timeoutInSec, int32_t* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus addNetwork(std::shared_ptr<::aidl::android::hardware::wifi::supplicant::ISupplicantStaNetwork>* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus addRxFilter(::aidl::android::hardware::wifi::supplicant::RxFilterType in_type) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus cancelWps() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus disconnect() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus enableAutoReconnect(bool in_enable) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus filsHlpAddRequest(const std::vector<uint8_t>& in_dst_mac, const std::vector<uint8_t>& in_pkt) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus filsHlpFlushRequest() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus generateDppBootstrapInfoForResponder(const std::vector<uint8_t>& in_macAddress, const std::string& in_deviceInfo, ::aidl::android::hardware::wifi::supplicant::DppCurve in_curve, ::aidl::android::hardware::wifi::supplicant::DppResponderBootstrapInfo* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus generateSelfDppConfiguration(const std::string& in_ssid, const std::vector<uint8_t>& in_privEcKey) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getConnectionCapabilities(::aidl::android::hardware::wifi::supplicant::ConnectionCapabilities* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getConnectionMloLinksInfo(::aidl::android::hardware::wifi::supplicant::MloLinksInfo* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getKeyMgmtCapabilities(::aidl::android::hardware::wifi::supplicant::KeyMgmtMask* _aidl_return) override { *_aidl_return = static_cast<KeyMgmtMask>(static_cast<int32_t>(KeyMgmtMask::WPA_PSK) | static_cast<int32_t>(KeyMgmtMask::NONE) | static_cast<int32_t>(KeyMgmtMask::SAE)); return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getMacAddress(std::vector<uint8_t>* _aidl_return) override { *_aidl_return = {0x02, 0x48, 0x79, 0x62, 0x72, 0x01}; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getName(std::string* _aidl_return) override { *_aidl_return = "wlan0"; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getNetwork(int32_t in_id, std::shared_ptr<::aidl::android::hardware::wifi::supplicant::ISupplicantStaNetwork>* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getType(::aidl::android::hardware::wifi::supplicant::IfaceType* _aidl_return) override { *_aidl_return = IfaceType::STA; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getWpaDriverCapabilities(::aidl::android::hardware::wifi::supplicant::WpaDriverCapabilitiesMask* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus initiateAnqpQuery(const std::vector<uint8_t>& in_macAddress, const std::vector<::aidl::android::hardware::wifi::supplicant::AnqpInfoId>& in_infoElements, const std::vector<::aidl::android::hardware::wifi::supplicant::Hs20AnqpSubtypes>& in_subTypes) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus initiateHs20IconQuery(const std::vector<uint8_t>& in_macAddress, const std::string& in_fileName) __attribute__((deprecated("No longer in use."))) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus initiateTdlsDiscover(const std::vector<uint8_t>& in_macAddress) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus initiateTdlsSetup(const std::vector<uint8_t>& in_macAddress) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus initiateTdlsTeardown(const std::vector<uint8_t>& in_macAddress) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus initiateVenueUrlAnqpQuery(const std::vector<uint8_t>& in_macAddress) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus listNetworks(std::vector<int32_t>* _aidl_return) override { _aidl_return->clear(); return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus reassociate() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus reconnect() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus registerCallback(const std::shared_ptr<::aidl::android::hardware::wifi::supplicant::ISupplicantStaIfaceCallback>& in_callback) override {
        {
            std::lock_guard<std::mutex> lk(mMu);
            mCb = in_callback;
            mLastConnected = false;
            mLastSsid.clear();
            mLastBssidStr.clear();
        }
        if (!mRunning.exchange(true)) {
            mPollThread = std::thread(&HdSupplicantStaIface::pollLoop, this);
        }
        ALOGI("registerCallback()");
        return ScopedAStatus::ok();
    }
    ::ndk::ScopedAStatus setQosPolicyFeatureEnabled(bool in_enable) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus sendQosPolicyResponse(int32_t in_qosPolicyRequestId, bool in_morePolicies, const std::vector<::aidl::android::hardware::wifi::supplicant::QosPolicyStatus>& in_qosPolicyStatusList) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus removeAllQosPolicies() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus removeDppUri(int32_t in_id) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus removeExtRadioWork(int32_t in_id) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus removeNetwork(int32_t in_id) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus removeRxFilter(::aidl::android::hardware::wifi::supplicant::RxFilterType in_type) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setBtCoexistenceMode(::aidl::android::hardware::wifi::supplicant::BtCoexistenceMode in_mode) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setBtCoexistenceScanModeEnabled(bool in_enable) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setCountryCode(const std::vector<uint8_t>& in_code) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setExternalSim(bool in_useExternalSim) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setMboCellularDataStatus(bool in_available) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setPowerSave(bool in_enable) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setSuspendModeEnabled(bool in_enable) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setWpsConfigMethods(::aidl::android::hardware::wifi::supplicant::WpsConfigMethods in_configMethods) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setWpsDeviceName(const std::string& in_name) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setWpsDeviceType(const std::vector<uint8_t>& in_type) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setWpsManufacturer(const std::string& in_manufacturer) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setWpsModelName(const std::string& in_modelName) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setWpsModelNumber(const std::string& in_modelNumber) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setWpsSerialNumber(const std::string& in_serialNumber) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus startDppConfiguratorInitiator(int32_t in_peerBootstrapId, int32_t in_ownBootstrapId, const std::string& in_ssid, const std::string& in_password, const std::string& in_psk, ::aidl::android::hardware::wifi::supplicant::DppNetRole in_netRole, ::aidl::android::hardware::wifi::supplicant::DppAkm in_securityAkm, const std::vector<uint8_t>& in_privEcKey, std::vector<uint8_t>* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus startDppEnrolleeInitiator(int32_t in_peerBootstrapId, int32_t in_ownBootstrapId) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus startDppEnrolleeResponder(int32_t in_listenChannel) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus startRxFilter() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus startWpsPbc(const std::vector<uint8_t>& in_bssid) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus startWpsPinDisplay(const std::vector<uint8_t>& in_bssid, std::string* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus startWpsPinKeypad(const std::string& in_pin) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus startWpsRegistrar(const std::vector<uint8_t>& in_bssid, const std::string& in_pin) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus stopDppInitiator() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus stopDppResponder(int32_t in_ownBootstrapId) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus stopRxFilter() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getSignalPollResults(std::vector<::aidl::android::hardware::wifi::supplicant::SignalPollResult>* _aidl_return) override {
        _aidl_return->clear();
        std::lock_guard<std::mutex> lk(mMu);
        if (mLastConnected) {
            SignalPollResult r;
            r.linkId = 0;
            r.currentRssiDbm = mLastRssi;
            r.txBitrateMbps = 100;
            r.rxBitrateMbps = 100;
            r.frequencyMhz = mLastFreq;
            _aidl_return->push_back(r);
        }
        return ScopedAStatus::ok();
    }
    ::ndk::ScopedAStatus addQosPolicyRequestForScs(const std::vector<::aidl::android::hardware::wifi::supplicant::QosPolicyScsData>& in_qosPolicyData, std::vector<::aidl::android::hardware::wifi::supplicant::QosPolicyScsRequestStatus>* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus removeQosPolicyForScs(const std::vector<uint8_t>& in_scsPolicyIds, std::vector<::aidl::android::hardware::wifi::supplicant::QosPolicyScsRequestStatus>* _aidl_return) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus configureMscs(const ::aidl::android::hardware::wifi::supplicant::MscsParams& in_params) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus disableMscs() override { return ScopedAStatus::ok(); }
};

class HdSupplicant : public BnSupplicant {
   public:
    ::ndk::ScopedAStatus addP2pInterface(const std::string& in_ifName, std::shared_ptr<::aidl::android::hardware::wifi::supplicant::ISupplicantP2pIface>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus addStaInterface(const std::string& in_ifName, std::shared_ptr<::aidl::android::hardware::wifi::supplicant::ISupplicantStaIface>* _aidl_return) override { 
        if (!mSta) mSta = ::ndk::SharedRefBase::make<HdSupplicantStaIface>();
        *_aidl_return = mSta;
        ALOGI("addStaInterface(%s)", in_ifName.c_str());
        return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getDebugLevel(::aidl::android::hardware::wifi::supplicant::DebugLevel* _aidl_return) override { *_aidl_return = DebugLevel::INFO; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getP2pInterface(const std::string& in_ifName, std::shared_ptr<::aidl::android::hardware::wifi::supplicant::ISupplicantP2pIface>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus getStaInterface(const std::string& in_ifName, std::shared_ptr<::aidl::android::hardware::wifi::supplicant::ISupplicantStaIface>* _aidl_return) override { 
        if (!mSta) mSta = ::ndk::SharedRefBase::make<HdSupplicantStaIface>();
        *_aidl_return = mSta;
        return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus isDebugShowKeysEnabled(bool* _aidl_return) override { *_aidl_return = false; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus isDebugShowTimestampEnabled(bool* _aidl_return) override { *_aidl_return = false; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus listInterfaces(std::vector<::aidl::android::hardware::wifi::supplicant::IfaceInfo>* _aidl_return) override { 
        IfaceInfo info;
        info.type = IfaceType::STA;
        info.name = "wlan0";
        *_aidl_return = {info};
        return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus registerCallback(const std::shared_ptr<::aidl::android::hardware::wifi::supplicant::ISupplicantCallback>& in_callback) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus removeInterface(const ::aidl::android::hardware::wifi::supplicant::IfaceInfo& in_ifaceInfo) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setConcurrencyPriority(::aidl::android::hardware::wifi::supplicant::IfaceType in_type) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setDebugParams(::aidl::android::hardware::wifi::supplicant::DebugLevel in_level, bool in_showTimestamp, bool in_showKeys) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus terminate() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus registerNonStandardCertCallback(const std::shared_ptr<::aidl::android::hardware::wifi::supplicant::INonStandardCertCallback>& in_callback) override { return unsupported(); }
   private:
    std::shared_ptr<HdSupplicantStaIface> mSta;
};

}  // namespace

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(4);
    ABinderProcess_startThreadPool();
    auto svc = ::ndk::SharedRefBase::make<HdSupplicant>();
    const std::string instance = std::string(HdSupplicant::descriptor) + "/default";
    binder_status_t st = AServiceManager_addService(svc->asBinder().get(), instance.c_str());
    if (st != STATUS_OK) {
        ALOGE("AServiceManager_addService(%s) failed: %d", instance.c_str(), st);
        return 1;
    }
    ALOGI("Registered %s", instance.c_str());
    ABinderProcess_joinThreadPool();
    return 0;
}
