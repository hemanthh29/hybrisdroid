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
- **Live footprint:** `~324–412 MiB` bare container RAM (`~4.2 GiB` available on host with active apps), `6–7s` cold boot, `0` crashes
- **Measured runtime:** Adreno 619 GLES 3.2, dynamic `60 ↔ 120 Hz` refresh rate (`60.00 Hz` idle / `120.00 Hz` active), `99.984%` `wl_buffer` dma-buf inode cache hit rate (`18,788` hits / `3` misses), **`hybrisdroid-doctor`: `31 pass, 0 warn, 0 fail`**, **`16/16` security audit PASS**, **`0` portability hardcodes**

## System Architecture

```mermaid
flowchart TB
    subgraph HOST["Sailfish OS Host (libhybris)"]
        LIP["Lipstick Wayland Compositor<br/>(/run/display/wayland-0)"]
        PA["PulseAudio<br/>(/run/user/100000/pulse/native)"]
        SFW["sensorfw<br/>(/run/sensord.sock + D-Bus)"]
        DCONF["dconf / MCE / profiled / ngfd / geoclue"]
        CONN["wpa_supplicant / ConnMan<br/>(hybrisdroid0 excluded)"]
        SET["Sailfish Settings Plugin<br/>(hybrisdroid.qml + hybrisdroid-ctld)"]
        WATCH["hybrisdroid-watcher / wm / notif /<br/>telepathy-cm / settings-sync /<br/>sensors-feed / wifi-scan / doctor"]
    end

    subgraph LXC["Headless LXC Container (isolated binderfs + Seccomp=2)"]
        INIT["droid-hal-init (PID 1, reduced caps)<br/>hybrisdroid-start (umask 022)"]
        PARTS["Read-only Host Android Partitions<br/>/system /system_ext /product /vendor /odm /apex<br/>(+ optional overlayfs for NikGapps / microG)"]
        SF["Stock Unmodified SurfaceFlinger<br/>(60↔120 Hz content detection)"]
        HWC["hybrisdroid-composer<br/>(IComposer@2.1 → android_wlegl v2)<br/>wl_buffer LRU cache + COMMIT_OK gate"]
        AUDIO["audio.primary.hybrisdroid<br/>(40/20ms, AUDIO_MODE_RINGTONE mute)"]
        CAM["hybrisdroid-camera-proxy<br/>(ICameraProvider@2.4 → host proxy)"]
        HLTH["hybrisdroid-health<br/>(uid=1000 IHealth V3 AIDL)"]
        SENS["hybrisdroid-sensors<br/>(ISensors@1.0, on-demand mask)"]
        MEDIA["hybrisdroid_c2 (mediacodec, rt 4)<br/>+ idmap2d"]
        SEC["keystore2 + hybrisdroid-keymaster<br/>(uid=1017, AES-256-GCM wrapped)"]
        APPS["Android Apps + hybrisdroid-home.apk<br/>+ HybrisDroidInput + HybrisDroidBackService<br/>+ HybrisDroidStatusBar.apk RRO"]
    end

    HWC <-->|"android_wlegl v2 + wl_shell v1<br/>qt_surface_extension v1"| LIP
    AUDIO <-->|"Unix socket"| PA
    SENS <-->|"Binary push + D-Bus lifecycle"| SFW
    WATCH <-->|"Zero-polling sync & IPC"| DCONF
    WATCH <-->|"hybrisdroid-wm / logcat"| HWC
    WATCH <-->|"AP scan JSON"| CONN
    SET <-->|"D-Bus (60 / Dynamic / 120 Hz)"| SF
    APPS --> SF --> HWC
    INIT --- PARTS
    INIT --- MEDIA
    INIT --- CAM
    INIT --- HLTH
    INIT --- SEC
```

### Key Design Choices
1. **Reuse host partitions, zero duplicate OS images:** `/system`, `/system_ext`, `/product`, `/vendor`, `/odm`, and `/apex` are bind-mounted read-only from the existing Android install. Optional GApps/microG and RRO overlays layer cleanly via container-only `overlayfs` without touching host partitions.
2. **Stock unmodified `SurfaceFlinger` (vs Waydroid's patched SF):** HybrisDroid intentionally keeps the host's stock `SurfaceFlinger`. Because stock `IComposerClient@2.1` does not tag buffers with package names and stops submitting buffers for background tasks, `hybrisdroid-composer` keeps each app's last `wl_buffer` attached to its own `wl_surface` and uses a **`COMMIT_OK` task-sync gate** (`800 ms` safety timeout) during Recents switches so wrong-app frames never bleed onto newly tapped cards.
3. **Zero-copy graphics & dynamic refresh rate:** Buffers stay in dma-buf/gralloc memory end-to-end via `android_wlegl v2`, with an 8-entry LRU `wl_buffer` inode cache keyed by `(st_dev, st_ino, width, height, stride, format)` (`99.984%` hit rate on `luigi`). `SurfaceFlinger` dynamically scales `60 ↔ 120 Hz` (configurable in **Settings → System → HybrisDroid** as `60 Hz` / `Dynamic` / `120 Hz`).
4. **Event-driven, zero-polling host bridges:**
   - **Sensors:** D-Bus is used only for session lifecycle; motion/orientation streams (`accel`, `mag`, `gyro`, `compass`, `rotation`) arrive via blocking binary push from `/run/sensord.sock` (`selectors.DefaultSelector()`), with automatic D-Bus fallback. Polling is strictly on-demand via `/data/local/tmp/hybrisdroid_sensors_active`.
   - **Orientation & Settings:** Two-way `orientationLock` sync and two-way settings sync (brightness `0–100 ↔ 0–255`, auto-brightness, dark/light theme, 12/24h time format) are driven by MCE/`dconf`/`ContentObserver` events with a `1.5s` echo guard.
5. **Isolated security boundary:**
   - Separate `binderfs` nodes (`puddlejumper`, `vndpuddlejumper`, `hwpuddlejumper`) prevent collisions with host Android HALs.
   - Reduced container PID 1 capabilities + `Seccomp=2` (`container/hybrisdroid.seccomp`).
   - `/dev/kmsg`, `/dev/qseecom`, raw block devices, `/dev/input/event0`, `/dev/video0`, and `/home/defaultuser` are masked/hidden.
   - `keystore2` and `hybrisdroid-keymaster` run as `uid=1017` (`CapEff=0`) with AES-256-GCM key wrapping (`HDKM1`).
   - `hybrisdroid-start` enforces `umask 022` so `/dev/__properties__/*` are always `0444` (preventing `zygote64` `SIGSEGV` crashes).
6. **Non-intrusive Android navigation & display:**
   - `HybrisDroidStatusBar.apk` static RRO reserves Sailfish's exact top cutout height in portrait (and `28dp` in landscape without black side bars) while zeroing `navigation_bar_*` so apps fill edge-to-edge.
   - `HybrisDroidBackService` provides a draggable `40dp` translucent `‹` pill using `TYPE_ACCESSIBILITY_OVERLAY` + `GLOBAL_ACTION_BACK` (zero notifications, zero bogus Recents cards, `canRetrieveWindowContent="false"`).
   - `hybrisdroid-watcher` closes the active Sailfish card when Android returns to `HomeActivity` on root-screen Back.

## Multi-Device Compatibility

~95% of HybrisDroid is device-independent. Every device-specific quirk is kept strictly inside `profiles/<codename>.conf`; all runtime bridges auto-detect host capabilities first and degrade gracefully.

| Subsystem | Runtime Auto-Detection (Preferred) | Profile Fallback / Override | Graceful Degradation |
|---|---|---|---|
| **Display size & touch** | `IWindowManager.getBaseDisplaySize(0, Point)` in `HybrisDroidInput` | `LCD_WIDTH`, `LCD_HEIGHT` | Works across arbitrary aspect ratios & orientations (`0°/90°/180°/270°`) |
| **Display density (DPI)** | Sailfish `dconf /lipstick/screen/primary/physicalDotsPerInch` | `LCD_DENSITY` | Rounds to nearest integer DPI (`390.5 → 391` on `luigi`) |
| **Cutout & status bar** | Sailfish `dconf /desktop/sailfish/silica/cutouts` (max `y+h` where `y==0`) | `CUTOUT_TOP_PX` (optional) | Flat-bezel devices (`0px`) skip `HybrisDroidStatusBar.apk` automatically |
| **Hardware/SW codecs** | Mirrors host `ro.media.xml_variant.codecs*`, `vendor.media.target_variant`, `vendor.media.system.build_codename`, `vendor.media.vpp.*` | `DISABLED_HW_CODECS`, `DISABLED_SW_CODECS` | Strips broken SoC codecs into container-only `/vendor/etc/media_codecs*.xml` overlays (zero host writes) |
| **Sensors** | Reads `/run/sensord.sock` binary push streams | — | Automatic fallback to D-Bus polling if socket is absent |
| **Wi-Fi positioning** | Auto-detects active iface from `/run/wpa_supplicant` & default route from `/proc/net/route` | — | Preserves last good AP list up to `60s` across transient empty `wpa_cli` windows |
| **Refresh rate** | Queries `SurfaceFlinger` display modes via `hybrisdroid-ctld` | — | Supports `60 Hz`, `Dynamic` (`60 ↔ 120 Hz`), and `120 Hz` |
| **Android partitions** | `SLOT_SUFFIX="auto"` | `HOST_ANDROID_MOUNTS` | Reuses device's existing `/system`, `/system_ext`, `/product`, `/vendor`, `/odm`, `/apex` |
| **Storage & binderfs** | — | `CONTAINER_ROOT`, `BINDER_DEV`, `VNDBINDER_DEV`, `HWBINDER_DEV` | Never collides with host `/dev/binder*` or rootfs |
| **Networking** | — | `BRIDGE_IF`, `BRIDGE_IP`, `DHCP_RANGE` | ConnMan blacklist prevents host interference with `hybrisdroid0`/`veth` |

### Porting to a New Sailfish OS `libhybris` Device
1. Copy `profiles/luigi.conf` to `profiles/<codename>.conf` (see `profiles/README.md`).
2. Adjust only device-specific keys: `DEVICE_CODENAME`, `LCD_WIDTH`/`LCD_HEIGHT`/`LCD_DENSITY`, `GPU_BACKEND` (`hybris-wlegl` | `kgsl-turnip` | `mesa-drm`), and any SoC codec quirks in `DISABLED_HW_CODECS`.
3. Optionally build a device-matched cutout RRO via `bridges/cutout-overlay/build.sh <portrait_px>` if the device has a top notch/punch-hole.
4. Run `hybrisdroid-setup` and `hybrisdroid-start` with your new profile.

## Repository Layout
- `container/` — LXC config, `hybrisdroid.seccomp`, isolated `binderfs` helper, minimal headless `init.rc` (`idmap2d`, `0`-device `hybrisdroid_cameraserver`), `hybrisdroid-setup`, `hybrisdroid-start`, `hybrisdroid-optimize`, `hybrisdroid-uninstall`
- `hwc-wayland/` — `IComposer@2.1` → `android_wlegl v2` wire client, `wl_buffer` LRU cache, `COMMIT_OK` task-sync gate (`build_composer.sh`)
- `bridges/`
  - **Audio & Haptics:** Native C `libpulse` `hybrisdroid-audio-daemon` (`sink.primary_output`, `8192 B` `AF_UNIX` cap, `40/20 ms` buffers, 4-byte `S16_LE` stereo alignment, `0 ms` `AUDIO_MODE_RINGTONE` HAL mute + `/run/hybrisdroid/ring_mute`), `ngfd` haptics, `profiled` tone sync
  - **Camera:** AppSupport-style `ICameraProvider@2.4` proxy bridge (`hybrisdroid-camera-host` + `hybrisdroid-camera-proxy`, host FMQ metadata queues, `configureStreams` caching, `/dev/video0` hidden from container)
  - **VoIP CallKit:** `hybrisdroid-telepathy-cm` (`protocol=sip`, `telepathy/` manager + D-Bus activation) bridging standard Android `CATEGORY_CALL` / `CallStyle` calls into unmodified stock Sailfish `voicecall-ui-jolla` with `OPEN_NOTIF` Accept/Decline, `CALL_REMOVED` remote hangup, `EXTRA_CALL_PERSON` caller name, and synced `.desktop` app labels
  - **Sensors & Rotation:** `/run/sensord.sock` push feed (`hybrisdroid-sensors-feed`), `ISensors@1.0`, two-way `orientationLock` sync
  - **Location & Network:** `geoclue` location helper, `hybrisdroid-wifi-scan` (`iw` live bitrate/freq), `HybrisDroidNet` (`WifiInfo` `COMPLETED` / link speed / frequency), `hybrisdroid-netd`, `hybrisdroid-dnsresolver`, ConnMan `main.conf.d` blacklist
  - **Health & Diagnostics:** Non-root `hybrisdroid-health` (`uid=1000` `IHealth` V3 AIDL), `hybrisdroid-doctor`, `scripts/check-portability.sh`
  - **UI & Sync:** `hybrisdroid-settings-sync`, `cutout-overlay/` (`HybrisDroidStatusBar.apk`), `HybrisDroidInput`, `HybrisDroidBackService`, Wayland/`IClipboard` sync
  - **Apps & Notifications:** `hybrisdroid-home.apk` (`HOME` shim + `NotifListenerService` + `Telecom` `InCallService`), `hybrisdroid-notif`, `hybrisdroid-watcher`, `hybrisdroid-wm`, `hybrisdroid-install`, `hybrisdroid-intents`, `hybrisdroid-app-sync`, `HybrisDroidIcons`
  - **Storage & Security:** `hybrisdroid-vold`, AES-256-GCM AOSP software Keymaster 4.0, scoped SELinux shim, `hybrisdroid-security-audit`
- `settings/` — Native Sailfish OS Silica plugin (**Settings → System → HybrisDroid**): runtime toggle, proxy-aware camera toggle, **Start on boot** (`hybrisdroid.service`), **Refresh rate** (`60 / Dynamic / 120 Hz`), **Display scaling** (`Auto / Compact / Larger`), **Restart runtime**, **Android storage**, auto-detected **Device** badge, **Sync tones / apps**, **Run health check** (`hybrisdroid-doctor`), D-Bus `hybrisdroid-ctld`, `hybrisdroid-installer.desktop`
- `profiles/` — Device profiles (`luigi.conf`) + schema (`profiles/README.md`)
- `rpm/` — Sailfish OS RPM packaging spec (`hybrisdroid.spec`)

## Status

### Core Architecture (Chapters 1–10)
- [x] **Chapter 1:** Project & environment setup
- [x] **Chapter 2:** Isolated LXC container foundation *(isolated `binderfs`, `0%` packet loss)*
- [x] **Chapter 3:** Minimal headless Android 14 boot *(`6–7s` cold boot, `sys.boot_completed=1`, `/dev/kmsg` → `/dev/null`, 7 persistent bloat APKs masked, `umask 022`)*
- [x] **Chapter 4:** Zero-copy graphics bridge *(Adreno 619 GLES 3.2, `android_wlegl v2`, `wl_buffer` inode cache, dynamic `60 ↔ 120 Hz`, edge-to-edge portrait + landscape)*
- [x] **Chapter 5:** Per-app Sailfish windows, icons & Settings plugin *(silent headless boot `surface=0`, per-app cards with `COMMIT_OK` gate, cutout-aware status bar & `0px` navbar, auto-detected DPI, 3-way refresh rate selector)*
- [x] **Chapter 6:** Essential host bridges *(storage, NAT/DNS, PulseAudio speaker/mic, tones, haptics, `/run/sensord.sock` push sensors, two-way `orientationLock` & settings sync, `geoclue` + Wi-Fi scan, clipboard, WebView)*
- [x] **Chapter 7:** Security hardening & isolation audit *(**16/16 PASS** — `Seccomp=2`, `uid=1017` keymaster/keystore2, AES-256-GCM wrapping, `binderfs max=1048576`, cross-app read denial, `0` crashes)*
- [x] **Chapter 8:** App store, `.apk`/`.apkm` MIME handler & NikGapps Core *(read-only `/product` `overlayfs`, Play Store, WhatsApp auto-synced, `HOME` shim, `NotifListenerService`, `Telecom` `InCallService` + GSM arbitration)*
- [~] **Chapter 9:** Packaging & universal profile schema *(`rpm/hybrisdroid.spec`, `container/hybrisdroid-uninstall`, `profiles/README.md` ready; RPM build in Sailfish Platform SDK & camera HAL arbitration pending)*
- [~] **Chapter 10:** Final verification *(live checks passed on `luigi`; pending: full host reboot test & `zypper in`/`rm` RPM test)*

### Beta → Release Roadmap
- [x] **Phase 1 — Stability & Rotation:** Two-way zero-polling `orientationLock` sync, `user_rotation` snap on launch, `HybrisDroidInput` panel auto-detection & Wayland timestamps, `umask 022` boot hardening
- [x] **Phase 2 — Sensors, Media & Performance:** On-demand `sensorfw` + `/run/sensord.sock` push feed (50 Hz motion, zero Nyquist aliasing), `META_DATA_FLUSH_COMPLETE`, `wifi-scan` auto-detect & busy-window cache, profile-driven `DISABLED_HW_CODECS` (masks broken `c2.qti.vp9.decoder` on `luigi`, keeps `c2.android.vp9.decoder`), `hybrisdroid_cameraserver` (0-device stub eliminating spam), `wl_buffer` dma-buf cache (`99.984%` hits), `hybrisdroid_c2` RT priority + SF composition cache, PulseAudio buffer tuning, dynamic `60 ↔ 120 Hz` refresh rate
- [x] **Phase 3 — Display, Settings & Navigation:** Auto DPI from `dconf`, zero-polling two-way settings sync (brightness, auto-brightness, dark/light theme, 12/24h time), `idmap2d` + cutout-aware `HybrisDroidStatusBar.apk` (`100px` portrait / `28dp` landscape / `0px` navbar), `speed-profile` ART dexopt, `TYPE_ACCESSIBILITY_OVERLAY` draggable Back pill, root-screen Back card close, 3-way refresh rate selector in Sailfish Settings
- [x] **Phase 4 — Multitasking & UX Polish:** Per-app Recents card switching + `COMMIT_OK` task-sync gate, notification privacy (no raw content in `logcat`), lockscreen VoIP call banners & persistent expanded alerts, cross-app compatibility verified on WhatsApp & Instagram
- [~] **Phase 5 — Release Hardening:** `hybrisdroid-autoconfig` + silent `quirks/`, non-root `hybrisdroid-health` (`IHealth` V3 AIDL), `hybrisdroid-doctor` (`31 pass, 0 warn, 0 fail`), `scripts/check-portability.sh` CI guard (`0` hardcodes), AppSupport-style `ICameraProvider@2.4` proxy bridge (Aperture + WhatsApp + Instagram verified live), low-latency audio/mic hardening (`sink.primary_output`, `8192 B` `AF_UNIX` cap, `40/20 ms` buffers, 4-byte alignment, `0 ms` `AUDIO_MODE_RINGTONE` mute), `HybrisDroidNet` live link speed/freq/`COMPLETED`, **`hybrisdroid-telepathy-cm`** native Sailfish `voicecall-ui` CallKit bridge (voice + video handoff verified live on WhatsApp & Instagram), and Settings plugin overhaul (`Start on boot`, `Restart`, `Display scaling`, `Storage`, `Device`, `Run health check`); remaining: `c2.qti.vp9.decoder` HW VP9 investigation, full host reboot soak test, optional `tombstoned`, BlueZ proxy evaluation, reproducible RPM builds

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
