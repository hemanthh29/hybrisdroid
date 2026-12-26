#!/system/bin/sh
# HybrisDroid minimal headless Android 14 bootstrap (Chapter 3a).
# Runs inside the isolated LXC container using /dev/binder* -> puddlejumper.

export PATH="/system/bin:/system/xbin:/system_ext/bin:/vendor/bin:/apex/com.android.runtime/bin:/apex/com.android.art/bin"
export ANDROID_ROOT="/system"
export ANDROID_DATA="/data"
export ANDROID_ART_ROOT="/apex/com.android.art"
export ANDROID_I18N_ROOT="/apex/com.android.i18n"
export ANDROID_TZDATA_ROOT="/apex/com.android.tzdata"
export ANDROID_RUNTIME_ROOT="/apex/com.android.runtime"

echo "[hybrisdroid-init] Starting minimal headless Android 14 services..."
echo "[hybrisdroid-init] Binder nodes:"
ls -l /dev/binder /dev/hwbinder /dev/vndbinder

# 1. Start core binder service managers on isolated puddlejumper nodes
SELINUX_STUB=/usr/libexec/droid-hybris/system/lib64/libselinux_stubs.so
if [ -f "$SELINUX_STUB" ]; then
    LD_PRELOAD="$SELINUX_STUB" /system/bin/servicemanager >/tmp/servicemanager.log 2>&1 &
    SM_PID=$!
    LD_PRELOAD="$SELINUX_STUB" /vendor/bin/vndservicemanager /dev/vndbinder >/tmp/vndservicemanager.log 2>&1 &
    VNDSM_PID=$!
else
    /system/bin/servicemanager >/tmp/servicemanager.log 2>&1 &
    SM_PID=$!
    /vendor/bin/vndservicemanager /dev/vndbinder >/tmp/vndservicemanager.log 2>&1 &
    VNDSM_PID=$!
fi
/system_ext/bin/hwservicemanager >/tmp/hwservicemanager.log 2>&1 &
HWSM_PID=$!

# 2. Optional lightweight logd
if [ -x /system/bin/logd ]; then
    /system/bin/logd >/tmp/logd.log 2>&1 &
fi

sleep 1
echo "[hybrisdroid-init] PIDs: servicemanager=$SM_PID hwservicemanager=$HWSM_PID vndservicemanager=$VNDSM_PID"
ps -o pid,comm 2>/dev/null || ps

# Keep container alive for inspection/attachment
trap "kill $SM_PID $HWSM_PID $VNDSM_PID 2>/dev/null || true; exit 0" TERM INT
while true; do
    sleep 60 &
    wait $!
done
