/*
 * HybrisDroid IVibrator AIDL Bridge -> Sailfish OS ngfd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers android.hardware.vibrator.IVibrator/default inside the container and
 * forwards haptic/vibration calls over /dev/socket/hybrisdroid_vibrator to the
 * Sailfish host `hybrisdroid-haptics` daemon (which calls ngfd over system D-Bus).
 *
 * Sailfish OS remains the single owner of the hardware vibration motor.
 */

#define LOG_TAG "hybrisdroid-vibrator"

#include <cstdio>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <android/hardware/vibrator/BnVibrator.h>
#include <binder/IServiceManager.h>
#include <binder/IPCThreadState.h>
#include <binder/ProcessState.h>
#include <log/log.h>

namespace {

using ::android::binder::Status;
using ::android::hardware::vibrator::BnVibrator;
using ::android::hardware::vibrator::Braking;
using ::android::hardware::vibrator::CompositeEffect;
using ::android::hardware::vibrator::CompositePrimitive;
using ::android::hardware::vibrator::Effect;
using ::android::hardware::vibrator::EffectStrength;
using ::android::hardware::vibrator::IVibrator;
using ::android::hardware::vibrator::IVibratorCallback;
using ::android::hardware::vibrator::PrimitivePwle;

constexpr const char* kVibSock = "/dev/socket/hybrisdroid_vibrator";

const char* effectName(Effect effect) {
    switch (effect) {
        case Effect::CLICK: return "CLICK";
        case Effect::DOUBLE_CLICK: return "DOUBLE_CLICK";
        case Effect::TICK: return "TICK";
        case Effect::THUD: return "THUD";
        case Effect::POP: return "POP";
        case Effect::HEAVY_CLICK: return "HEAVY_CLICK";
        case Effect::TEXTURE_TICK: return "TEXTURE_TICK";
        default: return "CLICK";
    }
}

class HybrisDroidVibrator final : public BnVibrator {
   private:
    int mFd = -1;
    struct sockaddr_un mAddr{};

    void sendCmd(const char* cmd) {
        if (mFd < 0) return;
        ::sendto(mFd, cmd, std::strlen(cmd), MSG_NOSIGNAL | MSG_DONTWAIT,
                 reinterpret_cast<const struct sockaddr*>(&mAddr), sizeof(mAddr));
    }

   public:
    HybrisDroidVibrator() {
        mFd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        mAddr.sun_family = AF_UNIX;
        std::strncpy(mAddr.sun_path, kVibSock, sizeof(mAddr.sun_path) - 1);
    }
    ~HybrisDroidVibrator() override {
        if (mFd >= 0) ::close(mFd);
    }

    Status getCapabilities(int32_t* _aidl_return) override {
        *_aidl_return = IVibrator::CAP_PERFORM_CALLBACK;
        return Status::ok();
    }
    Status off() override {
        sendCmd("OFF");
        return Status::ok();
    }
    Status on(int32_t timeoutMs, const ::android::sp<IVibratorCallback>& callback) override {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "ON %d", timeoutMs);
        sendCmd(buf);
        if (callback) callback->onComplete();
        return Status::ok();
    }
    Status perform(Effect effect, EffectStrength /*strength*/,
                   const ::android::sp<IVibratorCallback>& callback, int32_t* _aidl_return) override {
        char buf[48];
        std::snprintf(buf, sizeof(buf), "EFFECT %s", effectName(effect));
        sendCmd(buf);
        *_aidl_return = 25;
        if (callback) callback->onComplete();
        return Status::ok();
    }
    Status getSupportedEffects(std::vector<Effect>* _aidl_return) override {
        *_aidl_return = {Effect::CLICK, Effect::DOUBLE_CLICK, Effect::TICK,
                         Effect::THUD, Effect::POP, Effect::HEAVY_CLICK, Effect::TEXTURE_TICK};
        return Status::ok();
    }
    Status setAmplitude(float /*amplitude*/) override {
        return Status::fromExceptionCode(Status::EX_UNSUPPORTED_OPERATION);
    }
    Status setExternalControl(bool /*enabled*/) override {
        return Status::fromExceptionCode(Status::EX_UNSUPPORTED_OPERATION);
    }
    Status getCompositionDelayMax(int32_t* _aidl_return) override { *_aidl_return = 0; return Status::ok(); }
    Status getCompositionSizeMax(int32_t* _aidl_return) override { *_aidl_return = 0; return Status::ok(); }
    Status getSupportedPrimitives(std::vector<CompositePrimitive>* _aidl_return) override {
        _aidl_return->clear(); return Status::ok();
    }
    Status getPrimitiveDuration(CompositePrimitive /*primitive*/, int32_t* _aidl_return) override {
        *_aidl_return = 0; return Status::ok();
    }
    Status compose(const std::vector<CompositeEffect>& /*composite*/,
                   const ::android::sp<IVibratorCallback>& /*callback*/) override {
        return Status::fromExceptionCode(Status::EX_UNSUPPORTED_OPERATION);
    }
    Status getSupportedAlwaysOnEffects(std::vector<Effect>* _aidl_return) override {
        _aidl_return->clear(); return Status::ok();
    }
    Status alwaysOnEnable(int32_t /*id*/, Effect /*effect*/, EffectStrength /*strength*/) override {
        return Status::fromExceptionCode(Status::EX_UNSUPPORTED_OPERATION);
    }
    Status alwaysOnDisable(int32_t /*id*/) override {
        return Status::fromExceptionCode(Status::EX_UNSUPPORTED_OPERATION);
    }
    Status getResonantFrequency(float* _aidl_return) override { *_aidl_return = 0.0f; return Status::ok(); }
    Status getQFactor(float* _aidl_return) override { *_aidl_return = 0.0f; return Status::ok(); }
    Status getFrequencyResolution(float* _aidl_return) override { *_aidl_return = 0.0f; return Status::ok(); }
    Status getFrequencyMinimum(float* _aidl_return) override { *_aidl_return = 0.0f; return Status::ok(); }
    Status getBandwidthAmplitudeMap(std::vector<float>* _aidl_return) override {
        _aidl_return->clear(); return Status::ok();
    }
    Status getPwlePrimitiveDurationMax(int32_t* _aidl_return) override { *_aidl_return = 0; return Status::ok(); }
    Status getPwleCompositionSizeMax(int32_t* _aidl_return) override { *_aidl_return = 0; return Status::ok(); }
    Status getSupportedBraking(std::vector<Braking>* _aidl_return) override {
        _aidl_return->clear(); return Status::ok();
    }
    Status composePwle(const std::vector<PrimitivePwle>& /*composite*/,
                       const ::android::sp<IVibratorCallback>& /*callback*/) override {
        return Status::fromExceptionCode(Status::EX_UNSUPPORTED_OPERATION);
    }
};

}  // namespace

int main() {
    android::sp<android::ProcessState> proc(android::ProcessState::self());
    proc->startThreadPool();

    android::sp<HybrisDroidVibrator> vib = new HybrisDroidVibrator();
    auto sm = android::defaultServiceManager();
    sm->addService(android::String16("android.hardware.vibrator.IVibrator/default"), vib);

    ALOGI("Registered Sailfish ngfd IVibrator bridge (%s)", kVibSock);
    android::IPCThreadState::self()->joinThreadPool();
    return 0;
}
