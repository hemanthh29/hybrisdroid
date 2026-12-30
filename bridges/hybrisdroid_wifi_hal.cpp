/*
 * HybrisDroid android.hardware.wifi.IWifi/default AIDL Stub HAL (v2)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Reports a virtual STA-capable chip with interface "wlan0" so Android 14's
 * WifiService starts cleanly and reads real Sailfish scan results from
 * hybrisdroid-wifinl80211 (/data/local/tmp/hybrisdroid_wifi.json).
 *
 * Never touches Sailfish's real wlan0 hardware or wpa_supplicant.
 */

#define LOG_TAG "hybrisdroid-wifi-hal"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <aidl/android/hardware/wifi/BnWifi.h>
#include <aidl/android/hardware/wifi/BnWifiChip.h>
#include <aidl/android/hardware/wifi/BnWifiStaIface.h>
#include <aidl/android/hardware/wifi/IWifiEventCallback.h>
#include <aidl/android/hardware/wifi/WifiStatusCode.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <log/log.h>

namespace {

using ::aidl::android::hardware::wifi::BnWifi;
using ::aidl::android::hardware::wifi::BnWifiChip;
using ::aidl::android::hardware::wifi::BnWifiStaIface;
using ::aidl::android::hardware::wifi::IWifiChip;
using ::aidl::android::hardware::wifi::IWifiEventCallback;
using ::aidl::android::hardware::wifi::IWifiStaIface;
using ::aidl::android::hardware::wifi::IfaceConcurrencyType;
using ::aidl::android::hardware::wifi::WifiStatusCode;
using ::ndk::ScopedAStatus;

static ScopedAStatus unsupported() {
    return ScopedAStatus::fromServiceSpecificError(
        static_cast<int32_t>(WifiStatusCode::ERROR_NOT_SUPPORTED));
}

class HdWifiStaIface : public BnWifiStaIface {
   public:
    ::ndk::ScopedAStatus getName(std::string* _aidl_return) override { *_aidl_return = "wlan0"; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus configureRoaming(const ::aidl::android::hardware::wifi::StaRoamingConfig& in_config) override { return unsupported(); }
    ::ndk::ScopedAStatus disableLinkLayerStatsCollection() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus enableLinkLayerStatsCollection(bool in_debug) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus enableNdOffload(bool in_enable) override { return unsupported(); }
    ::ndk::ScopedAStatus getApfPacketFilterCapabilities(::aidl::android::hardware::wifi::StaApfPacketFilterCapabilities* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus getBackgroundScanCapabilities(::aidl::android::hardware::wifi::StaBackgroundScanCapabilities* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus getFeatureSet(int32_t* _aidl_return) override { *_aidl_return = 0; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getDebugRxPacketFates(std::vector<::aidl::android::hardware::wifi::WifiDebugRxPacketFateReport>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus getDebugTxPacketFates(std::vector<::aidl::android::hardware::wifi::WifiDebugTxPacketFateReport>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus getFactoryMacAddress(std::array<uint8_t, 6>* _aidl_return) override { *_aidl_return = {{0x02, 0x48, 0x79, 0x62, 0x72, 0x01}}; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getLinkLayerStats(::aidl::android::hardware::wifi::StaLinkLayerStats* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus getRoamingCapabilities(::aidl::android::hardware::wifi::StaRoamingCapabilities* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus installApfPacketFilter(const std::vector<uint8_t>& in_program) override { return unsupported(); }
    ::ndk::ScopedAStatus readApfPacketFilterData(std::vector<uint8_t>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus registerEventCallback(const std::shared_ptr<::aidl::android::hardware::wifi::IWifiStaIfaceEventCallback>& in_callback) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setMacAddress(const std::array<uint8_t, 6>& in_mac) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setRoamingState(::aidl::android::hardware::wifi::StaRoamingState in_state) override { return unsupported(); }
    ::ndk::ScopedAStatus setScanMode(bool in_enable) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus startBackgroundScan(int32_t in_cmdId, const ::aidl::android::hardware::wifi::StaBackgroundScanParameters& in_params) override { return unsupported(); }
    ::ndk::ScopedAStatus startDebugPacketFateMonitoring() override { return unsupported(); }
    ::ndk::ScopedAStatus startRssiMonitoring(int32_t in_cmdId, int32_t in_maxRssi, int32_t in_minRssi) override { return unsupported(); }
    ::ndk::ScopedAStatus startSendingKeepAlivePackets(int32_t in_cmdId, const std::vector<uint8_t>& in_ipPacketData, char16_t in_etherType, const std::array<uint8_t, 6>& in_srcAddress, const std::array<uint8_t, 6>& in_dstAddress, int32_t in_periodInMs) override { return unsupported(); }
    ::ndk::ScopedAStatus stopBackgroundScan(int32_t in_cmdId) override { return unsupported(); }
    ::ndk::ScopedAStatus stopRssiMonitoring(int32_t in_cmdId) override { return unsupported(); }
    ::ndk::ScopedAStatus stopSendingKeepAlivePackets(int32_t in_cmdId) override { return unsupported(); }
    ::ndk::ScopedAStatus setDtimMultiplier(int32_t in_multiplier) override { return unsupported(); }
    ::ndk::ScopedAStatus getCachedScanData(::aidl::android::hardware::wifi::CachedScanData* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus twtGetCapabilities(::aidl::android::hardware::wifi::TwtCapabilities* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus twtSessionSetup(int32_t in_cmdId, const ::aidl::android::hardware::wifi::TwtRequest& in_twtRequest) override { return unsupported(); }
    ::ndk::ScopedAStatus twtSessionUpdate(int32_t in_cmdId, int32_t in_sessionId, const ::aidl::android::hardware::wifi::TwtRequest& in_twtRequest) override { return unsupported(); }
    ::ndk::ScopedAStatus twtSessionSuspend(int32_t in_cmdId, int32_t in_sessionId) override { return unsupported(); }
    ::ndk::ScopedAStatus twtSessionResume(int32_t in_cmdId, int32_t in_sessionId) override { return unsupported(); }
    ::ndk::ScopedAStatus twtSessionTeardown(int32_t in_cmdId, int32_t in_sessionId) override { return unsupported(); }
    ::ndk::ScopedAStatus twtSessionGetStats(int32_t in_cmdId, int32_t in_sessionId) override { return unsupported(); }
};

class HdWifiChip : public BnWifiChip {
   public:
    ::ndk::ScopedAStatus configureChip(int32_t in_modeId) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus createApIface(std::shared_ptr<::aidl::android::hardware::wifi::IWifiApIface>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus createBridgedApIface(std::shared_ptr<::aidl::android::hardware::wifi::IWifiApIface>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus createNanIface(std::shared_ptr<::aidl::android::hardware::wifi::IWifiNanIface>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus createP2pIface(std::shared_ptr<::aidl::android::hardware::wifi::IWifiP2pIface>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus createRttController(const std::shared_ptr<::aidl::android::hardware::wifi::IWifiStaIface>& in_boundIface, std::shared_ptr<::aidl::android::hardware::wifi::IWifiRttController>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus createStaIface(std::shared_ptr<::aidl::android::hardware::wifi::IWifiStaIface>* _aidl_return) override { 
        if (!mSta) mSta = ::ndk::SharedRefBase::make<HdWifiStaIface>();
        *_aidl_return = mSta;
        ALOGI("createStaIface() -> wlan0");
        return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus enableDebugErrorAlerts(bool in_enable) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus flushRingBufferToFile() override { return unsupported(); }
    ::ndk::ScopedAStatus forceDumpToDebugRingBuffer(const std::string& in_ringName) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getApIface(const std::string& in_ifname, std::shared_ptr<::aidl::android::hardware::wifi::IWifiApIface>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus getApIfaceNames(std::vector<std::string>* _aidl_return) override { _aidl_return->clear(); return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getAvailableModes(std::vector<::aidl::android::hardware::wifi::IWifiChip::ChipMode>* _aidl_return) override { 
        ChipMode mode;
        mode.id = 0;
        ChipConcurrencyCombination combo;
        ChipConcurrencyCombinationLimit limit;
        limit.types.push_back(IfaceConcurrencyType::STA);
        limit.maxIfaces = 1;
        combo.limits.push_back(limit);
        mode.availableCombinations.push_back(combo);
        *_aidl_return = {mode};
        return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getFeatureSet(int32_t* _aidl_return) override { *_aidl_return = 0; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getDebugHostWakeReasonStats(::aidl::android::hardware::wifi::WifiDebugHostWakeReasonStats* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus getDebugRingBuffersStatus(std::vector<::aidl::android::hardware::wifi::WifiDebugRingBufferStatus>* _aidl_return) override { _aidl_return->clear(); return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getId(int32_t* _aidl_return) override { *_aidl_return = 0; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getMode(int32_t* _aidl_return) override { *_aidl_return = 0; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getNanIface(const std::string& in_ifname, std::shared_ptr<::aidl::android::hardware::wifi::IWifiNanIface>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus getNanIfaceNames(std::vector<std::string>* _aidl_return) override { _aidl_return->clear(); return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getP2pIface(const std::string& in_ifname, std::shared_ptr<::aidl::android::hardware::wifi::IWifiP2pIface>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus getP2pIfaceNames(std::vector<std::string>* _aidl_return) override { _aidl_return->clear(); return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getStaIface(const std::string& in_ifname, std::shared_ptr<::aidl::android::hardware::wifi::IWifiStaIface>* _aidl_return) override { 
        if (in_ifname == "wlan0") {
            if (!mSta) mSta = ::ndk::SharedRefBase::make<HdWifiStaIface>();
            *_aidl_return = mSta;
            return ScopedAStatus::ok();
        }
        return ScopedAStatus::fromServiceSpecificError(static_cast<int32_t>(WifiStatusCode::ERROR_INVALID_ARGS)); }
    ::ndk::ScopedAStatus getStaIfaceNames(std::vector<std::string>* _aidl_return) override { 
        _aidl_return->clear();
        if (mSta) _aidl_return->push_back("wlan0");
        return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getSupportedRadioCombinations(std::vector<::aidl::android::hardware::wifi::WifiRadioCombination>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus getWifiChipCapabilities(::aidl::android::hardware::wifi::WifiChipCapabilities* _aidl_return) override { *_aidl_return = {}; return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus getUsableChannels(::aidl::android::hardware::wifi::WifiBand in_band, int32_t in_ifaceModeMask, int32_t in_filterMask, std::vector<::aidl::android::hardware::wifi::WifiUsableChannel>* _aidl_return) override { _aidl_return->clear(); return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setAfcChannelAllowance(const ::aidl::android::hardware::wifi::AfcChannelAllowance& in_afcChannelAllowance) override { return unsupported(); }
    ::ndk::ScopedAStatus registerEventCallback(const std::shared_ptr<::aidl::android::hardware::wifi::IWifiChipEventCallback>& in_callback) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus removeApIface(const std::string& in_ifname) override { return unsupported(); }
    ::ndk::ScopedAStatus removeIfaceInstanceFromBridgedApIface(const std::string& in_brIfaceName, const std::string& in_ifaceInstanceName) override { return unsupported(); }
    ::ndk::ScopedAStatus removeNanIface(const std::string& in_ifname) override { return unsupported(); }
    ::ndk::ScopedAStatus removeP2pIface(const std::string& in_ifname) override { return unsupported(); }
    ::ndk::ScopedAStatus removeStaIface(const std::string& in_ifname) override { 
        mSta = nullptr;
        return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus requestChipDebugInfo(::aidl::android::hardware::wifi::IWifiChip::ChipDebugInfo* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus requestDriverDebugDump(std::vector<uint8_t>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus requestFirmwareDebugDump(std::vector<uint8_t>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus resetTxPowerScenario() override { return unsupported(); }
    ::ndk::ScopedAStatus selectTxPowerScenario(::aidl::android::hardware::wifi::IWifiChip::TxPowerScenario in_scenario) override { return unsupported(); }
    ::ndk::ScopedAStatus setCoexUnsafeChannels(const std::vector<::aidl::android::hardware::wifi::IWifiChip::CoexUnsafeChannel>& in_unsafeChannels, int32_t in_restrictions) override { return unsupported(); }
    ::ndk::ScopedAStatus setCountryCode(const std::array<uint8_t, 2>& in_code) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setLatencyMode(::aidl::android::hardware::wifi::IWifiChip::LatencyMode in_mode) override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus setMultiStaPrimaryConnection(const std::string& in_ifName) override { return unsupported(); }
    ::ndk::ScopedAStatus setMultiStaUseCase(::aidl::android::hardware::wifi::IWifiChip::MultiStaUseCase in_useCase) override { return unsupported(); }
    ::ndk::ScopedAStatus startLoggingToDebugRingBuffer(const std::string& in_ringName, ::aidl::android::hardware::wifi::WifiDebugRingBufferVerboseLevel in_verboseLevel, int32_t in_maxIntervalInSec, int32_t in_minDataSizeInBytes) override { return unsupported(); }
    ::ndk::ScopedAStatus stopLoggingToDebugRingBuffer() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus triggerSubsystemRestart() override { return ScopedAStatus::ok(); }
    ::ndk::ScopedAStatus enableStaChannelForPeerNetwork(int32_t in_channelCategoryEnableFlag) override { return unsupported(); }
    ::ndk::ScopedAStatus setMloMode(::aidl::android::hardware::wifi::IWifiChip::ChipMloMode in_mode) override { return unsupported(); }
    ::ndk::ScopedAStatus createApOrBridgedApIface(::aidl::android::hardware::wifi::IfaceConcurrencyType in_iface, const std::vector<::aidl::android::hardware::wifi::common::OuiKeyedData>& in_vendorData, std::shared_ptr<::aidl::android::hardware::wifi::IWifiApIface>* _aidl_return) override { return unsupported(); }
    ::ndk::ScopedAStatus setVoipMode(::aidl::android::hardware::wifi::IWifiChip::VoipMode in_mode) override { return ScopedAStatus::ok(); }
   private:
    std::shared_ptr<HdWifiStaIface> mSta;
};

class HdWifi : public BnWifi {
   public:
    ScopedAStatus getChip(int32_t in_chipId, std::shared_ptr<IWifiChip>* _aidl_return) override {
        std::lock_guard<std::mutex> lock(mMu);
        if (!mStarted) {
            return ScopedAStatus::fromServiceSpecificError(
                static_cast<int32_t>(WifiStatusCode::ERROR_NOT_STARTED));
        }
        if (in_chipId != 0) {
            return ScopedAStatus::fromServiceSpecificError(
                static_cast<int32_t>(WifiStatusCode::ERROR_INVALID_ARGS));
        }
        if (!mChip) mChip = ::ndk::SharedRefBase::make<HdWifiChip>();
        *_aidl_return = mChip;
        return ScopedAStatus::ok();
    }

    ScopedAStatus getChipIds(std::vector<int32_t>* _aidl_return) override {
        std::lock_guard<std::mutex> lock(mMu);
        if (!mStarted) {
            return ScopedAStatus::fromServiceSpecificError(
                static_cast<int32_t>(WifiStatusCode::ERROR_NOT_STARTED));
        }
        *_aidl_return = {0};
        return ScopedAStatus::ok();
    }

    ScopedAStatus isStarted(bool* _aidl_return) override {
        std::lock_guard<std::mutex> lock(mMu);
        *_aidl_return = mStarted;
        return ScopedAStatus::ok();
    }

    ScopedAStatus registerEventCallback(const std::shared_ptr<IWifiEventCallback>& in_cb) override {
        std::lock_guard<std::mutex> lock(mMu);
        if (in_cb) mCallbacks.push_back(in_cb);
        return ScopedAStatus::ok();
    }

    ScopedAStatus start() override {
        std::vector<std::shared_ptr<IWifiEventCallback>> cbs;
        {
            std::lock_guard<std::mutex> lock(mMu);
            if (mStarted) return ScopedAStatus::ok();
            mStarted = true;
            mChip = ::ndk::SharedRefBase::make<HdWifiChip>();
            cbs = mCallbacks;
        }
        ALOGI("IWifi::start() -> virtual STA chip 0 ready");
        for (const auto& cb : cbs) {
            if (cb) cb->onStart();
        }
        return ScopedAStatus::ok();
    }

    ScopedAStatus stop() override {
        std::vector<std::shared_ptr<IWifiEventCallback>> cbs;
        {
            std::lock_guard<std::mutex> lock(mMu);
            if (!mStarted) return ScopedAStatus::ok();
            mStarted = false;
            mChip = nullptr;
            cbs = mCallbacks;
        }
        ALOGI("IWifi::stop()");
        for (const auto& cb : cbs) {
            if (cb) cb->onStop();
        }
        return ScopedAStatus::ok();
    }

   private:
    std::mutex mMu;
    bool mStarted = false;
    std::shared_ptr<HdWifiChip> mChip;
    std::vector<std::shared_ptr<IWifiEventCallback>> mCallbacks;
};

}  // namespace

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(4);
    ABinderProcess_startThreadPool();
    auto svc = ::ndk::SharedRefBase::make<HdWifi>();
    const std::string instance = std::string(HdWifi::descriptor) + "/default";
    binder_status_t st = AServiceManager_addService(svc->asBinder().get(), instance.c_str());
    if (st != STATUS_OK) {
        ALOGE("AServiceManager_addService(%s) failed: %d", instance.c_str(), st);
        return 1;
    }
    ALOGI("Registered %s", instance.c_str());
    ABinderProcess_joinThreadPool();
    return 0;
}
