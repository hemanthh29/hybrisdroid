/*
 * HybrisDroid IVold Binder Stub (Chapter 3)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers the "vold" AIDL binder service inside the HybrisDroid container so
 * StorageManagerService completes boot cleanly WITHOUT ever touching host LVM
 * partitions, block devices, or /mnt/host_* bind mounts.
 *
 * Sailfish's LVM ext4 /home is already bind-mounted read-write at /data.
 */

#define LOG_TAG "hybrisdroid-vold"

#include <mutex>
#include <sys/stat.h>
#include <unistd.h>
#include <android/os/BnVold.h>
#include <android/os/IVoldListener.h>
#include <binder/IServiceManager.h>
#include <binder/IPCThreadState.h>
#include <binder/ProcessState.h>
#include <log/log.h>

namespace {

class HybrisDroidVold final : public ::android::os::BnVold {
   private:
    std::mutex mMu;
    ::android::sp<::android::os::IVoldListener> mListener;
    bool mAnnounced = false;

    void announceEmulatedVolume() {
        ::android::sp<::android::os::IVoldListener> l;
        {
            std::lock_guard<std::mutex> lock(mMu);
            if (!mListener || mAnnounced) return;
            l = mListener;
            mAnnounced = true;
        }
        const std::string volId = "emulated;0";
        l->onVolumeCreated(volId, ::android::os::IVold::VOLUME_TYPE_EMULATED, "", "", 0);
        l->onVolumePathChanged(volId, "/storage/emulated");
        l->onVolumeInternalPathChanged(volId, "/data/media");
        l->onVolumeMetadataChanged(volId, "fuse", "", "Shared Storage");
        l->onVolumeStateChanged(volId, ::android::os::IVold::VOLUME_STATE_MOUNTED, 0);
        ALOGI("Announced emulated shared storage volume %s -> /storage/emulated/0", volId.c_str());
    }

   public:
    ::android::binder::Status setListener(const ::android::sp<::android::os::IVoldListener>& listener) override {
        {
            std::lock_guard<std::mutex> lock(mMu);
            mListener = listener;
            mAnnounced = false;
        }
        return ::android::binder::Status::ok();
    }
    ::android::binder::Status abortFuse() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status monitor() override { announceEmulatedVolume(); return ::android::binder::Status::ok(); }
    ::android::binder::Status reset() override { announceEmulatedVolume(); return ::android::binder::Status::ok(); }
    ::android::binder::Status shutdown() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status onUserAdded(int32_t userId, int32_t userSerial, int32_t sharesStorageWithUserId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status onUserRemoved(int32_t userId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status onUserStarted(int32_t userId) override {
        if (userId == 0) {
            {
                std::lock_guard<std::mutex> lock(mMu);
                mAnnounced = false;
            }
            announceEmulatedVolume();
        }
        return ::android::binder::Status::ok();
    }
    ::android::binder::Status onUserStopped(int32_t userId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status addAppIds(const ::std::vector<::std::string>& packageNames, const ::std::vector<int32_t>& appIds) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status addSandboxIds(const ::std::vector<int32_t>& appIds, const ::std::vector<::std::string>& sandboxIds) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status onSecureKeyguardStateChanged(bool isShowing) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status partition(const ::std::string& diskId, int32_t partitionType, int32_t ratio) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status forgetPartition(const ::std::string& partGuid, const ::std::string& fsUuid) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status mount(const ::std::string& volId, int32_t mountFlags, int32_t mountUserId, const ::android::sp<::android::os::IVoldMountCallback>& callback) override {
        ::android::sp<::android::os::IVoldListener> l;
        {
            std::lock_guard<std::mutex> lock(mMu);
            l = mListener;
        }
        if (l) {
            l->onVolumePathChanged(volId, "/storage/emulated");
            l->onVolumeInternalPathChanged(volId, "/data/media");
            l->onVolumeStateChanged(volId, ::android::os::IVold::VOLUME_STATE_MOUNTED, mountUserId);
        }
        return ::android::binder::Status::ok();
    }
    ::android::binder::Status unmount(const ::std::string& volId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status format(const ::std::string& volId, const ::std::string& fsType) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status benchmark(const ::std::string& volId, const ::android::sp<::android::os::IVoldTaskListener>& listener) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status moveStorage(const ::std::string& fromVolId, const ::std::string& toVolId, const ::android::sp<::android::os::IVoldTaskListener>& listener) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status remountUid(int32_t uid, int32_t remountMode) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status remountAppStorageDirs(int32_t uid, int32_t pid, const ::std::vector<::std::string>& packageNames) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status unmountAppStorageDirs(int32_t uid, int32_t pid, const ::std::vector<::std::string>& packageNames) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setupAppDir(const ::std::string& path, int32_t appUid) override { mkdir(path.c_str(), 0700); chown(path.c_str(), appUid, appUid); return ::android::binder::Status::ok(); }
    ::android::binder::Status fixupAppDir(const ::std::string& path, int32_t appUid) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status ensureAppDirsCreated(const ::std::vector<::std::string>& paths, int32_t appUid) override { for (const auto& p : paths) { mkdir(p.c_str(), 0700); chown(p.c_str(), appUid, appUid); } return ::android::binder::Status::ok(); }
    ::android::binder::Status createObb(const ::std::string& sourcePath, int32_t ownerGid, ::std::string* _aidl_return) override { *_aidl_return = ""; return ::android::binder::Status::ok(); }
    ::android::binder::Status destroyObb(const ::std::string& volId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status fstrim(int32_t fstrimFlags, const ::android::sp<::android::os::IVoldTaskListener>& listener) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status runIdleMaint(bool needGC, const ::android::sp<::android::os::IVoldTaskListener>& listener) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status abortIdleMaint(const ::android::sp<::android::os::IVoldTaskListener>& listener) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status getStorageLifeTime(int32_t* _aidl_return) override { *_aidl_return = 0; return ::android::binder::Status::ok(); }
    ::android::binder::Status setGCUrgentPace(int32_t neededSegments, int32_t minSegmentThreshold, float dirtyReclaimRate, float reclaimWeight, int32_t gcPeriod, int32_t minGCSleepTime, int32_t targetDirtyRatio) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status refreshLatestWrite() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status getWriteAmount(int32_t* _aidl_return) override { *_aidl_return = 0; return ::android::binder::Status::ok(); }
    ::android::binder::Status mountAppFuse(int32_t uid, int32_t mountId, ::android::base::unique_fd* _aidl_return) override { *_aidl_return = ::android::base::unique_fd{}; return ::android::binder::Status::ok(); }
    ::android::binder::Status unmountAppFuse(int32_t uid, int32_t mountId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status fbeEnable() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status initUser0() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status mountFstab(const ::std::string& blkDevice, const ::std::string& mountPoint, const ::std::string& zonedDevice) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status encryptFstab(const ::std::string& blkDevice, const ::std::string& mountPoint, bool shouldFormat, const ::std::string& fsType, const ::std::string& zonedDevice) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setStorageBindingSeed(const ::std::vector<uint8_t>& seed) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status createUserStorageKeys(int32_t userId, bool ephemeral) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status destroyUserStorageKeys(int32_t userId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setCeStorageProtection(int32_t userId, const ::std::string& secret) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status getUnlockedUsers(::std::vector<int32_t>* _aidl_return) override {
        if (_aidl_return) *_aidl_return = {0};
        return ::android::binder::Status::ok();
    }
    ::android::binder::Status unlockCeStorage(int32_t userId, const ::std::string& secret) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status lockCeStorage(int32_t userId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status prepareUserStorage(const ::std::optional<::std::string>& uuid, int32_t userId, int32_t storageFlags) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status destroyUserStorage(const ::std::optional<::std::string>& uuid, int32_t userId, int32_t storageFlags) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status prepareSandboxForApp(const ::std::string& packageName, int32_t appId, const ::std::string& sandboxId, int32_t userId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status destroySandboxForApp(const ::std::string& packageName, const ::std::string& sandboxId, int32_t userId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status startCheckpoint(int32_t retry) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status needsCheckpoint(bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status needsRollback(bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status isCheckpointing(bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status abortChanges(const ::std::string& device, bool retry) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status commitChanges() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status prepareCheckpoint() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status restoreCheckpoint(const ::std::string& device) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status restoreCheckpointPart(const ::std::string& device, int32_t count) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status markBootAttempt() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status supportsCheckpoint(bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status supportsBlockCheckpoint(bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status supportsFileCheckpoint(bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status resetCheckpoint() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status earlyBootEnded() override { return ::android::binder::Status::ok(); }
    ::android::binder::Status createStubVolume(const ::std::string& sourcePath, const ::std::string& mountPath, const ::std::string& fsType, const ::std::string& fsUuid, const ::std::string& fsLabel, int32_t flags, ::std::string* _aidl_return) override { *_aidl_return = ""; return ::android::binder::Status::ok(); }
    ::android::binder::Status destroyStubVolume(const ::std::string& volId) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status openAppFuseFile(int32_t uid, int32_t mountId, int32_t fileId, int32_t flags, ::android::base::unique_fd* _aidl_return) override { *_aidl_return = ::android::base::unique_fd{}; return ::android::binder::Status::ok(); }
    ::android::binder::Status incFsEnabled(bool* _aidl_return) override { *_aidl_return = false; return ::android::binder::Status::ok(); }
    ::android::binder::Status mountIncFs(const ::std::string& backingPath, const ::std::string& targetDir, int32_t flags, const ::std::string& sysfsName, ::android::os::incremental::IncrementalFileSystemControlParcel* _aidl_return) override { *_aidl_return = ::android::os::incremental::IncrementalFileSystemControlParcel{}; return ::android::binder::Status::ok(); }
    ::android::binder::Status unmountIncFs(const ::std::string& dir) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status setIncFsMountOptions(const ::android::os::incremental::IncrementalFileSystemControlParcel& control, bool enableReadLogs, bool enableReadTimeouts, const ::std::string& sysfsName) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status bindMount(const ::std::string& sourceDir, const ::std::string& targetDir) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status destroyDsuMetadataKey(const ::std::string& dsuSlot) override { return ::android::binder::Status::ok(); }
    ::android::binder::Status getStorageSize(int64_t* _aidl_return) override { *_aidl_return = 0; return ::android::binder::Status::ok(); }
    ::android::binder::Status getStorageRemainingLifetime(int32_t* _aidl_return) override { *_aidl_return = 0; return ::android::binder::Status::ok(); }
};

}  // namespace

int main() {
    android::sp<android::ProcessState> proc(android::ProcessState::self());
    proc->startThreadPool();

    android::sp<HybrisDroidVold> vold = new HybrisDroidVold();
    auto sm = android::defaultServiceManager();
    sm->addService(android::String16("vold"), vold);

    ALOGI("Registered isolated 'vold' AIDL stub (no host block/mount access)");
    android::IPCThreadState::self()->joinThreadPool();
    return 0;
}
