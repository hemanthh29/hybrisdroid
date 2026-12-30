# HybrisDroid

> **NOTE — Experimental Release Candidate (`v0.9.x`)**
> - `hybrisdroid-keymaster` runs **non-root (`keystore:keystore`, `CapEff=0`)** using AOSP's `PureSoftKeymasterContext` (`SecurityLevel::SOFTWARE`) wrapped with **AES-256-GCM** (`HDKM1`, `0600` key at `/data/misc/keystore/.hybrisdroid_wrap_key`; Sailfish `/home` encryption remains the primary at-rest boundary).
> - `libhybrisdroid_selinux.so` is a **permissive compatibility shim** scoped strictly to `apexd`, `keystore2`, and `zygote` (not an enforcing MAC boundary).
> - Container PID 1 runs with reduced capabilities and **`Seccomp=2`** (`container/hybrisdroid.seccomp`).

Open-source, lightweight, **per-app** Android 14 (`ap2a`) runtime for Sailfish OS (`libhybris`) devices.

Instead of downloading a duplicate `system.img`/`vendor.img` or running an Android desktop inside a single window, HybrisDroid reuses the device's **already-installed Android partitions** inside a minimal headless LXC container with isolated `binderfs`, zero-copy `android_wlegl v2` Wayland surfaces, and native Sailfish OS bridges.

## Reference Device
- **Realme 10 Pro 5G** (`RMX3660` / `luigi`, Qualcomm SM6375)
- **Base OS:** LineageOS 21 (Android 14 `ap2a`) + Sailfish OS 5.1.0.11 (Pispala)
- **Live footprint:** `~324–412 MiB` bare container RAM (`~902 MiB` with NikGapps Core + Play Store + WhatsApp), `~4.7 GiB` RAM available on host, `6–7s` cold boot, load average `~0.05` idle, `0` crashes
- **Measured runtime:** Adreno 619 GLES 3.2, dynamic `60 ↔ 120 Hz` refresh rate (`60.00 Hz` idle / `120.00 Hz` active), `99.984%` `wl_buffer` dma-buf inode cache hit rate (`18,788` hits / `3` misses), `16/16` security audit PASS

## Architecture & Layout
- `container/` — LXC config, `hybrisdroid.seccomp`, isolated `binderfs` helper (`puddlejumper`), minimal headless `init.rc` (including `idmap2d` and `0`-device `hybrisdroid_cameraserver`), `hybrisdroid-setup` (profile-driven `DISABLED_HW_CODECS` / `DISABLED_SW_CODECS` codec masking + `dconf` cutout auto-detect), `hybrisdroid-start` (`umask 022`, mirrored vendor media variant props, optional read-only `/product` `overlayfs` for NikGapps/microG), `hybrisdroid-optimize` (auto DPI from `dconf` + `speed-profile` ART dexopt), `hybrisdroid-uninstall`
- `hwc-wayland/` — Zero-dependency Android 14 `IComposer@2.1` → `android_wlegl v2` + `wl_shell v1` + `qt_surface_extension v1` Wayland wire client, dma-buf inode `wl_buffer` LRU cache (8 entries), `acquireFence` → `outPresentFence` forwarding, and `COMMIT_OK` task-sync gate for clean per-app Recents card switching without patching `SurfaceFlinger`
- `bridges/`
  - **Audio & Haptics:** PulseAudio speaker & mic HAL (`audio.primary.hybrisdroid` + `source.primary_input`, tuned `20ms`/`40ms` buffers), `ngfd` haptics (`hybrisdroid-vibrator` + `hybrisdroid-haptics`), `profiled` tone sync
  - **Sensors & Rotation:** Event-driven `/run/sensord.sock` binary push feed (`hybrisdroid-sensors-feed`, on-demand `sensorfw` polling with D-Bus fallback), native Sailfish Orientation + `accel`/`mag`/`gyro`/`compass`/`rotation`/`als`/`prox`, zero-polling two-way `orientationLock` sync
  - **Location & Network:** `geoclue` location helper, `hybrisdroid-wifi-scan` (auto-detected iface, `/proc/net/route`, transient-empty protection), `hybrisdroid-netd`, `hybrisdroid-dnsresolver`, ConnMan `hybrisdroid0`/`veth` blacklist
  - **UI & System Sync:** `hybrisdroid-settings-sync` (zero-polling two-way brightness, auto-brightness, dark/light theme, 12/24h time format), `cutout-overlay/` (`HybrisDroidStatusBar.apk` RRO matching Sailfish cutout height + `0px` navbar), `HybrisDroidInput` (auto-detected display size, preserved Wayland touch timestamps), `HybrisDroidBackService` (draggable `TYPE_ACCESSIBILITY_OVERLAY` Back pill — zero notifications, zero bogus Recents cards), Wayland/`IClipboard` sync
  - **Apps, Notifications & Calls:** `hybrisdroid-home.apk` (`HOME` shim + `NotifListenerService` + `Telecom` `InCallService`), `hybrisdroid-notif` (instant `PendingIntent` chat deep-link + GSM arbitration), `hybrisdroid-watcher` (auto `/data/app` sync, FCM-safe recents close, root-screen Back card close, `COMMIT_OK` task sync), `hybrisdroid-wm`, `hybrisdroid-install` (`.apk`/`.apkm`/`.xapk`), `hybrisdroid-intents`, `hybrisdroid-app-sync`, `HybrisDroidIcons`
  - **Storage & Security:** `hybrisdroid-vold` + shared `Files` storage, AES-256-GCM AOSP software Keymaster 4.0, scoped permissive SELinux shim, `hybrisdroid-security-audit`
- `settings/` — Native Sailfish OS Silica plugin (**Settings → System → HybrisDroid**) with 3-way refresh rate selector (`60 Hz` / `Dynamic` / `120 Hz`), D-Bus-activated `hybrisdroid-ctld`, and `hybrisdroid-installer.desktop` MIME handler
- `profiles/` — Device-specific GPU/codec/partition profiles (`luigi.conf`) + universal porter schema (`profiles/README.md`)
- `rpm/` — Sailfish OS RPM packaging spec (`hybrisdroid.spec`)

## Status

### Core Architecture (Chapters 1–10)
- [x] **Chapter 1:** Project & environment setup
- [x] **Chapter 2:** Isolated LXC container foundation *(isolated `binderfs`, `0%` packet loss)*
- [x] **Chapter 3:** Minimal headless Android 14 boot *(`6–7s` cold boot, `sys.boot_completed=1`, `/dev/kmsg` → `/dev/null`, 7 persistent bloat APKs masked, `umask 022`)*
- [x] **Chapter 4:** Zero-copy graphics bridge *(Adreno 619 GLES 3.2, `android_wlegl v2`, `wl_buffer` inode cache, dynamic `60 ↔ 120 Hz`, edge-to-edge portrait + landscape)*
- [x] **Chapter 5:** Per-app Sailfish windows, icons & Settings plugin *(silent headless boot `surface=0`, per-app cards with `COMMIT_OK` switching gate, cutout-aware status bar & `0px` navbar, auto-detected DPI, 3-way refresh rate selector)*
- [x] **Chapter 6:** Essential host bridges *(storage, NAT/DNS, PulseAudio speaker/mic, tones, haptics, `/run/sensord.sock` push sensors, two-way `orientationLock` & settings sync, `geoclue` + Wi-Fi scan, clipboard, WebView)*
- [x] **Chapter 7:** Security hardening & isolation audit *(**16/16 PASS** — `Seccomp=2` on PID 1, `uid=1017` keymaster/keystore2, AES-256-GCM blob wrapping, `binderfs max=1048576`, cross-app read denial verified, `0` crashes)*
- [x] **Chapter 8:** App store, `.apk`/`.apkm` MIME handler & NikGapps Core *(container-only read-only `/product` `overlayfs`, Play Store, WhatsApp auto-synced, `HOME` shim, `NotifListenerService`, `Telecom` `InCallService` + GSM arbitration)*
- [~] **Chapter 9:** Packaging & universal profile schema *(`rpm/hybrisdroid.spec`, `container/hybrisdroid-uninstall`, `profiles/README.md` ready; RPM build in Sailfish Platform SDK & camera HAL arbitration pending)*
- [~] **Chapter 10:** Final verification *(live checks passed on `luigi`; pending: full host reboot test & `zypper in`/`rm` RPM test)*

### Beta → Release Roadmap
- [x] **Phase 1 — Stability & Rotation:** Two-way zero-polling `orientationLock` sync, `user_rotation` snap on launch, `HybrisDroidInput` panel auto-detection & Wayland timestamps, `umask 022` boot hardening
- [x] **Phase 2 — Sensors, Media & Performance:** On-demand `sensorfw` + `/run/sensord.sock` push feed (50 Hz motion, zero Nyquist aliasing), `META_DATA_FLUSH_COMPLETE`, `wifi-scan` auto-detect & busy-window cache, profile-driven `DISABLED_HW_CODECS` (masks broken `c2.qti.vp9.decoder` on `luigi`, keeps `c2.android.vp9.decoder`), `hybrisdroid_cameraserver` (0-device stub eliminating spam), `wl_buffer` dma-buf cache (`99.984%` hits), `hybrisdroid_c2` RT priority + SF composition cache, PulseAudio buffer tuning, dynamic `60 ↔ 120 Hz` refresh rate
- [x] **Phase 3 — Display, Settings & Navigation:** Auto DPI from `dconf`, zero-polling two-way settings sync (brightness, auto-brightness, dark/light theme, 12/24h time), `idmap2d` + cutout-aware `HybrisDroidStatusBar.apk` (`100px` portrait / `28dp` landscape / `0px` navbar), `speed-profile` ART dexopt, `TYPE_ACCESSIBILITY_OVERLAY` draggable Back pill, root-screen Back card close, 3-way refresh rate selector in Sailfish Settings
- [~] **Phase 4 — Multitasking & UX Polish:** Per-app Recents card switching + `COMMIT_OK` task-sync gate *(deployed, pending user sign-off)*; remaining: notification privacy (remove raw text from `logcat`), bidirectional `Sailfish → Android` clipboard, Camera2/mic universal pass, background media pause
- [ ] **Phase 5 — Release Hardening:** BlueZ ↔ Android Bluetooth proxy evaluation, multi-device hardcode guard CI check, `hybrisdroid-doctor`, reproducible RPM builds

## Quick Start (`luigi`)
```sh
hybrisdroid-binders
hybrisdroid-net.sh start
hybrisdroid-setup /home/.hybrisdroid/profiles/luigi.conf
hybrisdroid-start /home/.hybrisdroid/profiles/luigi.conf
```
Control anytime from **Sailfish OS Settings → System → HybrisDroid**. Install any `.apk`, `.apkm`, or `.xapk` by tapping it in Sailfish Files or running `hybrisdroid-install <file>`.

## License
BSD-3-Clause (`LICENSE`).
