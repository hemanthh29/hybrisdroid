# HybrisDroid

> **WARNING — Experimental Research Preview (WIP)**
> HybrisDroid is under active development and **not ready for real credentials or daily-driver apps**.
> - `hybrisdroid-keymaster` uses AOSP's `PureSoftKeymasterContext` (`SecurityLevel::SOFTWARE`), which uses integrity-assured key blobs (HMAC integrity, **not** secret-key encryption of raw key material) and still runs as `root` under a reduced capability bounding set.
> - `libhybrisdroid_selinux.so` is a **permissive compatibility shim**, not an enforcing MAC boundary.
> - Full container hardening (Chapter 7) is a **required prerequisite** before third-party APK installation (Chapter 8).

Open-source, lightweight, **per-app** Android runtime for Sailfish OS (`libhybris`) devices.

Instead of downloading a duplicate `system.img`/`vendor.img` or running an Android desktop inside a single window, HybrisDroid reuses the device's **already-installed Android partitions** inside a minimal headless LXC container with isolated `binderfs`, zero-copy `android_wlegl` Wayland surfaces, and native Sailfish OS bridges.

## Reference Device
- **Realme 10 Pro 5G** (`RMX3660` / `luigi`, Qualcomm SM6375)
- **Base OS:** LineageOS 21 (Android 14 `ap2a`) + Sailfish OS 5.1.0.11 (Pispala)

## Layout
- `container/` — LXC config, isolated `binderfs` helper (`puddlejumper`), minimal headless `init.rc`
- `hwc-wayland/` — Android 14 `IComposer@2.1` → `android_wlegl v2` Wayland bridge
- `bridges/` — AOSP software Keymaster 4.0 build script, isolated HIDL/AIDL stubs, SELinux compatibility shim
- `profiles/` — Device-specific GPU/partition profiles (default: `luigi.conf`)
- `rpm/` — Sailfish OS RPM packaging spec

## Status
- [x] Chapter 1: Project & environment setup
- [x] Chapter 2: Isolated LXC container foundation *(verified live: isolated `binderfs`, `0%` packet loss)*
- [x] Chapter 3: Minimal headless Android 14 boot *(verified live: `sys.boot_completed=1`, `222` services, `235` packages, `296.72 MiB` RAM, `keystore2` at `uid=1017`)*
- [x] Chapter 4: Zero-copy graphics bridge *(verified live: Adreno 619 `android_wlegl v2` + `xdg_wm_base v6`, ~58 FPS, `23` FDs, working multi-touch via `HybrisDroidInput`, `0` crashes)*
- [ ] Chapter 5: Per-app Sailfish windows & covers
- [ ] Chapter 6: Essential host bridges (audio, notifications, storage, DNS, intents, sensors, optional GNSS)
- [ ] Chapter 7: Security hardening & isolation audit *(required before third-party APKs)*
- [ ] Chapter 8: App store (`F-Droid` / `Aurora Store`), APK handler & optional `microG`
- [ ] Chapter 9: Camera & universal RPM packaging
- [ ] Chapter 10: Final verification checklist

## License
BSD-3-Clause (`LICENSE`).
