/*
 * HybrisDroid IDnsResolver Binder Stub (Chapter 3)
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "hybrisdroid-dnsresolver"

#include <android/net/BnDnsResolver.h>
#include <binder/IServiceManager.h>
#include <binder/IPCThreadState.h>
#include <binder/ProcessState.h>
#include <log/log.h>

namespace {

class HybrisDroidDnsResolver final : public ::android::net::BnDnsResolver {
   public:
    ::android::binder::Status isAlive(bool* _aidl_return) override { *_aidl_return = true; return ::android::binder::Status::ok(); }
    ::android::binder::Status registerEventListener(const ::android::sp<::android::net::metrics::INetdEventListener>& listener) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setResolverConfiguration(const ::android::net::ResolverParamsParcel& resolverParams) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status getResolverInfo(int32_t netId, ::std::vector<::std::string>* servers, ::std::vector<::std::string>* domains, ::std::vector<::std::string>* tlsServers, ::std::vector<int32_t>* params, ::std::vector<int32_t>* stats, ::std::vector<int32_t>* wait_for_pending_req_timeout_count) override {
        if (servers) *servers = {"1.1.1.1", "8.8.8.8"};
        if (domains) *domains = {};
        if (tlsServers) *tlsServers = {};
        if (params) *params = {5000, 2, 16, 16, 8, 64};
        if (stats) *stats = {};
        if (wait_for_pending_req_timeout_count) *wait_for_pending_req_timeout_count = {0};
        return ::android::binder::Status::ok();
    }
    ::android::binder::Status startPrefix64Discovery(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status stopPrefix64Discovery(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status getPrefix64(int32_t netId, ::std::string* _aidl_return) override { *_aidl_return = ""; return ::android::binder::Status::ok(); }
    ::android::binder::Status createNetworkCache(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status destroyNetworkCache(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setLogSeverity(int32_t logSeverity) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status flushNetworkCache(int32_t netId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setPrefix64(int32_t netId, const ::std::string& prefix) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status registerUnsolicitedEventListener(const ::android::sp<::android::net::resolv::aidl::IDnsResolverUnsolicitedEventListener>& listener) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setResolverOptions(int32_t netId, const ::android::net::ResolverOptionsParcel& optionParams) override { return ::android::binder::Status::ok(); }
};

}  // namespace

int main() {
    android::sp<android::ProcessState> proc(android::ProcessState::self());
    proc->startThreadPool();

    android::sp<HybrisDroidDnsResolver> dns = new HybrisDroidDnsResolver();
    auto sm = android::defaultServiceManager();
    sm->addService(android::String16("dnsresolver"), dns);

    ALOGI("Registered isolated 'dnsresolver' AIDL stub");
    android::IPCThreadState::self()->joinThreadPool();
    return 0;
}
