# HybrisDroid

> **NOTE — Experimental Release Candidate (`v0.9.0`)**
> - `hybrisdroid-keymaster` runs **non-root (`keystore:keystore`, `CapEff=0`)** using AOSP's `PureSoftKeymasterContext` (`SecurityLevel::SOFTWARE`) wrapped with **AES-256-GCM** (`HDKM1`, `0600` key at `/data/misc/keystore/.hybrisdroid_wrap_key`; Sailfish `/home` encryption remains the primary at-rest boundary).
> - `libhybrisdroid_selinux.so` is a **permissive compatibility shim** scoped strictly to `apexd`, `keystore2`, and `zygote` (not an enforcing MAC boundary).
> - Container PID 1 runs with reduced capabilities and **`Seccomp=2`** (`container/hybrisdroid.seccomp`).

Open-source, lightweight, **per-app** Android 14 (`ap2a`) runtime for Sailfish OS (`libhybris`) devices.

Instead of downloading a duplicate `system.img`/`vendor.img` or running an Android desktop inside a single window, HybrisDroid reuses the device's **already-installed Android partitions** inside a minimal headless LXC container with isolated `binderfs`, zero-copy `android_wlegl v2` Wayland surfaces, and native Sailfish OS bridges.

## Reference Device
- **Realme 10 Pro 5G** (`RMX3660` / `luigi`, Qualcomm SM6375)
- **Base OS:** LineageOS 21 (Android 14 `ap2a`) + Sailfish OS 5.1.0.11 (Pispala)
- **Live footprint:** `~324–412 MiB` bare container RAM (`~902 MiB` with NikGapps Core + Play Store + WhatsApp), `~4.7 GiB` RAM available on host, `6–7s` cold boot, load average `~0.05` idle, `0` crashes

## Layout
- `container/` — LXC config, `hybrisdroid.seccomp`, isolated `binderfs` helper (`puddlejumper`), minimal headless `init.rc`, one-command `hybrisdroid-start` (with optional read-only `/product` `overlayfs` for NikGapps/microG), `hybrisdroid-optimize`, `hybrisdroid-uninstall`
- `hwc-wayland/` — Zero-dependency Android 14 `IComposer@2.1` → `android_wlegl v2` + `wl_shell v1` + `qt_surface_extension v1` Wayland wire client
- `bridges/` — PulseAudio speaker & mic HAL (`audio.primary.hybrisdroid` + `source.primary_input`), `ngfd` haptics (`hybrisdroid-vibrator` + `hybrisdroid-haptics`), `sensorfw` auto-rotation + 4/4 raw `ISensors@1.0` sensors, `profiled` tone sync, `geoclue` location helper, Wayland/`IClipboard` sync, `hybrisdroid-vold`, `hybrisdroid-netd`, `hybrisdroid-dnsresolver`, `hybrisdroid-notif` (instant `NotifListenerService` + `PendingIntent` chat deep-link + GSM arbitration), `hybrisdroid-home.apk` (`HOME` shim + `NotifListenerService` + `Telecom` `InCallService`), `hybrisdroid-install` (`.apk`/`.apkm`/`.xapk`), `hybrisdroid-intents`, `hybrisdroid-app-sync`, `hybrisdroid-watcher` (with auto `/data/app` sync + FCM-safe recents close), `HybrisDroidInput` (0°/90°/180°/270° rotated touch), `HybrisDroidIcons`, AES-256-GCM AOSP software Keymaster 4.0, SELinux shim, `hybrisdroid-security-audit`
- `settings/` — Native Sailfish OS Silica plugin (**Settings → System → HybrisDroid**) + D-Bus-activated `hybrisdroid-ctld` + `hybrisdroid-installer.desktop` MIME handler
- `profiles/` — Device-specific GPU/partition profiles (`luigi.conf`) + universal porter schema (`profiles/README.md`)
- `rpm/` — Sailfish OS RPM packaging spec (`hybrisdroid.spec`)

## Status
- [x] **Chapter 1:** Project & environment setup
- [x] **Chapter 2:** Isolated LXC container foundation *(isolated `binderfs`, `0%` packet loss)*
- [x] **Chapter 3:** Minimal headless Android 14 boot *(`6–7s` cold boot, `sys.boot_completed=1`, `/dev/kmsg` → `/dev/null`, 7 persistent bloat APKs masked)*
- [x] **Chapter 4:** Zero-copy graphics bridge *(Adreno 619 GLES 3.2, `android_wlegl v2`, edge-to-edge portrait + landscape, rotated multi-touch)*
- [x] **Chapter 5:** Per-app Sailfish windows, icons & Settings plugin *(silent headless boot `surface=0`, per-app cards, FCM-safe recents close, stock top status bar, no bottom navbar, `391 dpi`, native Sailfish Settings plugin)*
- [x] **Chapter 6:** Essential host bridges *(`hybrisdroid-vold` + `Files` shared storage, NAT/DNS, PulseAudio speaker + `source.primary_input` mic, `profiled` tones, `internal.db` 224 rows, `ngfd` haptics, `sensorfw` rotation + 4/4 sensors, `geoclue` location, clipboard sync, Chrome multiprocess WebView)*
- [x] **Chapter 7:** Security hardening & isolation audit *(**16/16 PASS** — `Seccomp=2` on PID 1, `uid=1017` keymaster/keystore2, AES-256-GCM blob wrapping, `binderfs max=1048576`, cross-app read denial verified, `0` crashes)*
- [x] **Chapter 8:** App store, `.apk`/`.apkm` MIME handler & NikGapps Core *(container-only read-only `/product` `overlayfs`, Play Store `55.1.15-34`, WhatsApp auto-synced, headless `HOME` shim, instant `NotifListenerService` + `PendingIntent` chat deep-links, `Telecom` `InCallService` + GSM arbitration + VoIP fallback)*
- [~] **Chapter 9:** Packaging & universal profile schema *(`rpm/hybrisdroid.spec`, `container/hybrisdroid-uninstall`, `profiles/README.md` ready; RPM build in Sailfish Platform SDK & camera HAL arbitration pending)*
- [~] **Chapter 10:** Final verification *(live checks passed: `6–7s` boot, `0.05` load avg, Adreno 619, 16/16 security audit, `0` host core dumps/journal crashes; pending: full host reboot test & `zypper in`/`rm` RPM test)*

## Quick Start (`luigi`)
```sh
hybrisdroid-binders
hybrisdroid-net.sh start
hybrisdroid-setup /home/.hybrisdroid/profiles/luigi.conf
hybrisdroid-start /home/.hybrisdroid/profiles/luigi.conf
```
Control anytime from **Sailfish OS Settings → System → HybrisDroid**. Install any `.apk` or `.apkm` by tapping it in Sailfish Files or running `hybrisdroid-install <file>`.

## License
BSD-3-Clause (`LICENSE`).
