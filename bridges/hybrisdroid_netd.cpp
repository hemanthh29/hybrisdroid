/*
 * HybrisDroid INetd Binder Stub (Chapter 3)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers the "netd" AIDL binder service inside the HybrisDroid container so
 * system_server completes boot cleanly on Sailfish kernels regardless of BPF/JIT
 * config — networking is already handled by the isolated bridge (192.168.241.2/24).
 */

#define LOG_TAG "hybrisdroid-netd"

#include <arpa/inet.h>
#include <net/if.h>
#include <net/route.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <android/net/BnNetd.h>
#include <binder/IServiceManager.h>
#include <binder/IPCThreadState.h>
#include <binder/ProcessState.h>
#include <log/log.h>

namespace {

class HybrisDroidNetd final : public ::android::net::BnNetd {
   public:
    ::android::binder::Status isAlive(bool* _aidl_return) override { *_aidl_return = true; return ::android::binder::Status::ok(); }
    ::android::binder::Status firewallReplaceUidChain(const ::std::string& chainName, bool isAllowlist, const ::std::vector<int32_t>& uids, bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status bandwidthEnableDataSaver(bool enable, bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status networkCreatePhysical(int32_t netId, int32_t permission) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkCreateVpn(int32_t netId, bool secure) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkDestroy(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkAddInterface(int32_t netId, const ::std::string& iface) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkRemoveInterface(int32_t netId, const ::std::string& iface) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkAddUidRanges(int32_t netId, const ::std::vector<::android::net::UidRangeParcel>& uidRanges) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkRemoveUidRanges(int32_t netId, const ::std::vector<::android::net::UidRangeParcel>& uidRanges) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkRejectNonSecureVpn(bool add, const ::std::vector<::android::net::UidRangeParcel>& uidRanges) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status socketDestroy(const ::std::vector<::android::net::UidRangeParcel>& uidRanges, const ::std::vector<int32_t>& exemptUids) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherApplyDnsInterfaces(bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherGetStats(::std::vector<::android::net::TetherStatsParcel>* _aidl_return) override { _aidl_return->clear(); return ::android::binder::Status::ok(); }
    ::android::binder::Status interfaceAddAddress(const ::std::string& ifName, const ::std::string& addrString, int32_t prefixLength) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status interfaceDelAddress(const ::std::string& ifName, const ::std::string& addrString, int32_t prefixLength) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status getProcSysNet(int32_t ipversion, int32_t which, const ::std::string& ifname, const ::std::string& parameter, ::std::string* _aidl_return) override { *_aidl_return = ""; return ::android::binder::Status::ok(); }
    ::android::binder::Status setProcSysNet(int32_t ipversion, int32_t which, const ::std::string& ifname, const ::std::string& parameter, const ::std::string& value) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecSetEncapSocketOwner(const ::android::os::ParcelFileDescriptor& socket, int32_t newUid) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecAllocateSpi(int32_t transformId, const ::std::string& sourceAddress, const ::std::string& destinationAddress, int32_t spi, int32_t* _aidl_return) override { *_aidl_return = 0; return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecAddSecurityAssociation(int32_t transformId, int32_t mode, const ::std::string& sourceAddress, const ::std::string& destinationAddress, int32_t underlyingNetId, int32_t spi, int32_t markValue, int32_t markMask, const ::std::string& authAlgo, const ::std::vector<uint8_t>& authKey, int32_t authTruncBits, const ::std::string& cryptAlgo, const ::std::vector<uint8_t>& cryptKey, int32_t cryptTruncBits, const ::std::string& aeadAlgo, const ::std::vector<uint8_t>& aeadKey, int32_t aeadIcvBits, int32_t encapType, int32_t encapLocalPort, int32_t encapRemotePort, int32_t interfaceId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecDeleteSecurityAssociation(int32_t transformId, const ::std::string& sourceAddress, const ::std::string& destinationAddress, int32_t spi, int32_t markValue, int32_t markMask, int32_t interfaceId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecApplyTransportModeTransform(const ::android::os::ParcelFileDescriptor& socket, int32_t transformId, int32_t direction, const ::std::string& sourceAddress, const ::std::string& destinationAddress, int32_t spi) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecRemoveTransportModeTransform(const ::android::os::ParcelFileDescriptor& socket) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecAddSecurityPolicy(int32_t transformId, int32_t selAddrFamily, int32_t direction, const ::std::string& tmplSrcAddress, const ::std::string& tmplDstAddress, int32_t spi, int32_t markValue, int32_t markMask, int32_t interfaceId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecUpdateSecurityPolicy(int32_t transformId, int32_t selAddrFamily, int32_t direction, const ::std::string& tmplSrcAddress, const ::std::string& tmplDstAddress, int32_t spi, int32_t markValue, int32_t markMask, int32_t interfaceId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecDeleteSecurityPolicy(int32_t transformId, int32_t selAddrFamily, int32_t direction, int32_t markValue, int32_t markMask, int32_t interfaceId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecAddTunnelInterface(const ::std::string& deviceName, const ::std::string& localAddress, const ::std::string& remoteAddress, int32_t iKey, int32_t oKey, int32_t interfaceId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecUpdateTunnelInterface(const ::std::string& deviceName, const ::std::string& localAddress, const ::std::string& remoteAddress, int32_t iKey, int32_t oKey, int32_t interfaceId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecRemoveTunnelInterface(const ::std::string& deviceName) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status wakeupAddInterface(const ::std::string& ifName, const ::std::string& prefix, int32_t mark, int32_t mask) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status wakeupDelInterface(const ::std::string& ifName, const ::std::string& prefix, int32_t mark, int32_t mask) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setIPv6AddrGenMode(const ::std::string& ifName, int32_t mode) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status idletimerAddInterface(const ::std::string& ifName, int32_t timeout, const ::std::string& classLabel) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status idletimerRemoveInterface(const ::std::string& ifName, int32_t timeout, const ::std::string& classLabel) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status strictUidCleartextPenalty(int32_t uid, int32_t policyPenalty) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status clatdStart(const ::std::string& ifName, const ::std::string& nat64Prefix, ::std::string* _aidl_return) override { *_aidl_return = ""; return ::android::binder::Status::ok(); }
    ::android::binder::Status clatdStop(const ::std::string& ifName) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipfwdEnabled(bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status ipfwdGetRequesterList(::std::vector<::std::string>* _aidl_return) override { _aidl_return->clear(); return ::android::binder::Status::ok(); }
    ::android::binder::Status ipfwdEnableForwarding(const ::std::string& requester) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipfwdDisableForwarding(const ::std::string& requester) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipfwdAddInterfaceForward(const ::std::string& fromIface, const ::std::string& toIface) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipfwdRemoveInterfaceForward(const ::std::string& fromIface, const ::std::string& toIface) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status bandwidthSetInterfaceQuota(const ::std::string& ifName, int64_t bytes) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status bandwidthRemoveInterfaceQuota(const ::std::string& ifName) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status bandwidthSetInterfaceAlert(const ::std::string& ifName, int64_t bytes) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status bandwidthRemoveInterfaceAlert(const ::std::string& ifName) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status bandwidthSetGlobalAlert(int64_t bytes) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status bandwidthAddNaughtyApp(int32_t uid) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status bandwidthRemoveNaughtyApp(int32_t uid) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status bandwidthAddNiceApp(int32_t uid) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status bandwidthRemoveNiceApp(int32_t uid) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherStart(const ::std::vector<::std::string>& dhcpRanges) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherStop() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherIsEnabled(bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherInterfaceAdd(const ::std::string& ifName) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherInterfaceRemove(const ::std::string& ifName) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherInterfaceList(::std::vector<::std::string>* _aidl_return) override { _aidl_return->clear(); return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherDnsSet(int32_t netId, const ::std::vector<::std::string>& dnsAddrs) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherDnsList(::std::vector<::std::string>* _aidl_return) override { _aidl_return->clear(); return ::android::binder::Status::ok(); }
    ::android::binder::Status networkAddRoute(int32_t netId, const ::std::string& ifName, const ::std::string& destination, const ::std::string& nextHop) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkRemoveRoute(int32_t netId, const ::std::string& ifName, const ::std::string& destination, const ::std::string& nextHop) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkAddLegacyRoute(int32_t netId, const ::std::string& ifName, const ::std::string& destination, const ::std::string& nextHop, int32_t uid) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkRemoveLegacyRoute(int32_t netId, const ::std::string& ifName, const ::std::string& destination, const ::std::string& nextHop, int32_t uid) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkGetDefault(int32_t* _aidl_return) override { *_aidl_return = 0; return ::android::binder::Status::ok(); }
    ::android::binder::Status networkSetDefault(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkClearDefault() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkSetPermissionForNetwork(int32_t netId, int32_t permission) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkSetPermissionForUser(int32_t permission, const ::std::vector<int32_t>& uids) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkClearPermissionForUser(const ::std::vector<int32_t>& uids) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status trafficSetNetPermForUids(int32_t permission, const ::std::vector<int32_t>& uids) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkSetProtectAllow(int32_t uid) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkSetProtectDeny(int32_t uid) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkCanProtect(int32_t uid, bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status firewallSetFirewallType(int32_t firewalltype) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status firewallSetInterfaceRule(const ::std::string& ifName, int32_t firewallRule) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status firewallSetUidRule(int32_t childChain, int32_t uid, int32_t firewallRule) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status firewallEnableChildChain(int32_t childChain, bool enable) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status interfaceGetList(::std::vector<::std::string>* _aidl_return) override {
        if (_aidl_return) {
            _aidl_return->clear();
            _aidl_return->push_back("eth0");
        }
        return ::android::binder::Status::ok();
    }
    ::android::binder::Status interfaceGetCfg(const ::std::string& ifName, ::android::net::InterfaceConfigurationParcel* _aidl_return) override {
        if (_aidl_return) {
            _aidl_return->ifName = ifName;
            _aidl_return->hwAddr = "02:48:79:62:72:01";
            _aidl_return->ipv4Addr = "192.168.241.2";
            _aidl_return->prefixLength = 24;
            _aidl_return->flags = {"up", "running", "broadcast", "multicast"};
        }
        return ::android::binder::Status::ok();
    }
    ::android::binder::Status interfaceSetCfg(const ::android::net::InterfaceConfigurationParcel& cfg) override {
        // Strictly allow configuring container-local eth0 only (no host netns access).
        if (cfg.ifName == "eth0" && !cfg.ipv4Addr.empty() && cfg.prefixLength > 0 && cfg.prefixLength <= 32) {
            int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
            if (sock >= 0) {
                struct ifreq ifr{};
                strncpy(ifr.ifr_name, "eth0", IFNAMSIZ - 1);
                auto* sin = reinterpret_cast<struct sockaddr_in*>(&ifr.ifr_addr);
                sin->sin_family = AF_INET;
                if (::inet_pton(AF_INET, cfg.ipv4Addr.c_str(), &sin->sin_addr) == 1) {
                    ::ioctl(sock, SIOCSIFADDR, &ifr);
                    // Preserve default route via Sailfish bridge (192.168.241.1) after IP change.
                    struct rtentry rt{};
                    auto* dst = reinterpret_cast<struct sockaddr_in*>(&rt.rt_dst);
                    auto* gw = reinterpret_cast<struct sockaddr_in*>(&rt.rt_gateway);
                    auto* mask = reinterpret_cast<struct sockaddr_in*>(&rt.rt_genmask);
                    dst->sin_family = AF_INET;
                    gw->sin_family = AF_INET;
                    mask->sin_family = AF_INET;
                    ::inet_pton(AF_INET, "192.168.241.1", &gw->sin_addr);
                    rt.rt_flags = RTF_UP | RTF_GATEWAY;
                    char dev[] = "eth0";
                    rt.rt_dev = dev;
                    ::ioctl(sock, SIOCADDRT, &rt);
                }
                ::close(sock);
            }
        }
        return ::android::binder::Status::ok();
    }
    ::android::binder::Status interfaceSetIPv6PrivacyExtensions(const ::std::string& ifName, bool enable) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status interfaceClearAddrs(const ::std::string& ifName) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status interfaceSetEnableIPv6(const ::std::string& ifName, bool enable) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status interfaceSetMtu(const ::std::string& ifName, int32_t mtu) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherAddForward(const ::std::string& intIface, const ::std::string& extIface) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherRemoveForward(const ::std::string& intIface, const ::std::string& extIface) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setTcpRWmemorySize(const ::std::string& rmemValues, const ::std::string& wmemValues) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status registerUnsolicitedEventListener(const ::android::sp<::android::net::INetdUnsolicitedEventListener>& listener) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status firewallAddUidInterfaceRules(const ::std::string& ifName, const ::std::vector<int32_t>& uids) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status firewallRemoveUidInterfaceRules(const ::std::vector<int32_t>& uids) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status trafficSwapActiveStatsMap() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status getOemNetd(::android::sp<::android::IBinder>* _aidl_return) override { *_aidl_return = ::android::sp<::android::IBinder>{}; return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherStartWithConfiguration(const ::android::net::TetherConfigParcel& config) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status getFwmarkForNetwork(int32_t netId, ::android::net::MarkMaskParcel* _aidl_return) override { *_aidl_return = ::android::net::MarkMaskParcel{}; return ::android::binder::Status::ok(); }
    ::android::binder::Status networkAddRouteParcel(int32_t netId, const ::android::net::RouteInfoParcel& routeInfo) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkUpdateRouteParcel(int32_t netId, const ::android::net::RouteInfoParcel& routeInfo) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkRemoveRouteParcel(int32_t netId, const ::android::net::RouteInfoParcel& routeInfo) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherOffloadRuleAdd(const ::android::net::TetherOffloadRuleParcel& rule) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherOffloadRuleRemove(const ::android::net::TetherOffloadRuleParcel& rule) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherOffloadGetStats(::std::vector<::android::net::TetherStatsParcel>* _aidl_return) override { _aidl_return->clear(); return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherOffloadSetInterfaceQuota(int32_t ifIndex, int64_t quotaBytes) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status tetherOffloadGetAndClearStats(int32_t ifIndex, ::android::net::TetherStatsParcel* _aidl_return) override { *_aidl_return = ::android::net::TetherStatsParcel{}; return ::android::binder::Status::ok(); }
    ::android::binder::Status networkCreate(const ::android::net::NativeNetworkConfig& config) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkAddUidRangesParcel(const ::android::net::netd::aidl::NativeUidRangeConfig& uidRangesConfig) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status networkRemoveUidRangesParcel(const ::android::net::netd::aidl::NativeUidRangeConfig& uidRangesConfig) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ipSecMigrate(const ::android::net::IpSecMigrateInfoParcel& migrateInfo) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setNetworkAllowlist(const ::std::vector<::android::net::netd::aidl::NativeUidRangeConfig>& allowedNetworks) override { return ::android::binder::Status::ok(); }
};

}  // namespace

int main() {
    android::sp<android::ProcessState> proc(android::ProcessState::self());
    proc->startThreadPool();

    android::sp<HybrisDroidNetd> netd = new HybrisDroidNetd();
    auto sm = android::defaultServiceManager();
    sm->addService(android::String16("netd"), netd);

    ALOGI("Registered isolated 'netd' AIDL stub (no host routing/iptables changes)");
    android::IPCThreadState::self()->joinThreadPool();
    return 0;
}
