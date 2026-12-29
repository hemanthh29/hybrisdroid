# HybrisDroid

> **WARNING — Experimental Research Preview (WIP)**
> HybrisDroid is under active development and **not ready for real credentials or untrusted daily-driver APKs**.
> - `hybrisdroid-keymaster` runs **non-root (`keystore:keystore`, `CapEff=0`)** using AOSP's `PureSoftKeymasterContext` (`SecurityLevel::SOFTWARE`), which uses integrity-assured key blobs (HMAC integrity, **not** secret-key encryption of raw key material).
> - `libhybrisdroid_selinux.so` is a **permissive compatibility shim** scoped to `keystore2`, not an enforcing MAC boundary.
> - Full container hardening (**Chapter 7**) is a **required prerequisite** before third-party APK installation (**Chapter 8**).

Open-source, lightweight, **per-app** Android 14 (`ap2a`) runtime for Sailfish OS (`libhybris`) devices.

Instead of downloading a duplicate `system.img`/`vendor.img` or running an Android desktop inside a single window, HybrisDroid reuses the device's **already-installed Android partitions** inside a minimal headless LXC container with isolated `binderfs`, zero-copy `android_wlegl v2` Wayland surfaces, and native Sailfish OS bridges.

## Reference Device
- **Realme 10 Pro 5G** (`RMX3660` / `luigi`, Qualcomm SM6375)
- **Base OS:** LineageOS 21 (Android 14 `ap2a`) + Sailfish OS 5.1.0.11 (Pispala)
- **Live footprint:** `~412–644 MiB` container RAM (`~59 MiB` across all 5 host daemons), `~5.1 GiB` RAM free on host, `0` crashes

## Layout
- `container/` — LXC config, isolated `binderfs` helper (`puddlejumper`), minimal headless `init.rc`, one-command `hybrisdroid-start`, `hybrisdroid-optimize`
- `hwc-wayland/` — Zero-dependency Android 14 `IComposer@2.1` → `android_wlegl v2` + `wl_shell v1` + `qt_surface_extension v1` Wayland wire client
- `bridges/` — PulseAudio HAL (`audio.primary.hybrisdroid`), `ngfd` haptics (`hybrisdroid-vibrator` + `hybrisdroid-haptics`), `sensorfw` auto-rotation, `profiled` tone sync, `geoclue` location helper, Wayland/`IClipboard` helpers, `hybrisdroid-vold`, `hybrisdroid-netd`, `hybrisdroid-dnsresolver`, `hybrisdroid-notif`, `hybrisdroid-intents`, `hybrisdroid-app-sync`, `hybrisdroid-watcher`, `HybrisDroidInput` (0°/90°/180°/270° rotated touch), `HybrisDroidIcons`, AOSP software Keymaster 4.0, SELinux shim
- `settings/` — Native Sailfish OS Silica plugin (**Settings → System → HybrisDroid**) + D-Bus-activated `hybrisdroid-ctld` (Start/Stop, RAM/IP/apps, Open Android Settings, Sync Tones/Apps, Back/Home/Recents)
- `profiles/` — Device-specific GPU/partition profiles (default: `luigi.conf`)
- `rpm/` — Sailfish OS RPM packaging spec

## Status
- [x] **Chapter 1:** Project & environment setup
- [x] **Chapter 2:** Isolated LXC container foundation *(verified live: isolated `binderfs` `501,4/5/6`, `0%` packet loss)*
- [x] **Chapter 3:** Minimal headless Android 14 boot *(verified live: one-command `hybrisdroid-start`, `sys.boot_completed=1`, `hybrisdroid-keymaster` at `keystore:keystore`, `/dev/kmsg` → `/dev/null`, 7 persistent bloat APKs masked)*
- [x] **Chapter 4:** Zero-copy graphics bridge *(verified live: Adreno 619 GLES 3.2, `android_wlegl v2`, `wl_shell v1`, edge-to-edge portrait + both left/right landscape, rotated multi-touch, `hasActiveSurface()` guard, `0` crashes)*
- [x] **Chapter 5:** Per-app Sailfish windows, icons & Settings plugin *(core verified live: silent headless boot `surface=0`, per-app cards + private `wl_shm` snapshot, `qt_extended_surface.close` → `am force-stop` + `stack remove` for Settings, `pong()` fix, stock top status bar, no bottom navbar, `391 dpi`, clean 2-app drawer `Chrome` + `Files`, native Sailfish Settings plugin; pending polish: two-way automatic clipboard sync daemon)*
- [x] **Chapter 6:** Essential host bridges *(core verified live: `hybrisdroid-vold` + `Files` shared storage across all Zygote views, `eth0` NAT + DNS `HTTP 200` in `~72 ms`, audible PulseAudio `pacat --latency-msec=60`, Sailfish `profiled` default tones `content://0@media/external/audio/media/{16,17,18}`, `ngfd` haptics, `sensorfw` auto-rotation, `geoclue` location helper, notifications, `xdg-open` intents, full 5-service media stack, Chrome 159 multiprocess WebView; pending optional: raw `ISensors` beyond rotation, `internal.db` `/product/media/audio/` rows)*
- [ ] **Chapter 7:** Security hardening & isolation audit *(required before third-party APKs: key-blob encryption, LXC `seccomp`, Binder auth audit, `binderfs max=`, cross-app read denial probe)*
- [ ] **Chapter 8:** App store (`F-Droid` / `Aurora Store`), `.apk` MIME handler & optional `microG`
- [ ] **Chapter 9:** Camera arbitration, multi-device profile schema & RPM packaging
- [ ] **Chapter 10:** Final verification checklist

## Quick Start (`luigi`)
```sh
hybrisdroid-binders
hybrisdroid-net.sh start
hybrisdroid-setup /home/.hybrisdroid/profiles/luigi.conf
hybrisdroid-start /home/.hybrisdroid/profiles/luigi.conf
```
Control anytime from **Sailfish OS Settings → System → HybrisDroid**.

## License
BSD-3-Clause (`LICENSE`).
