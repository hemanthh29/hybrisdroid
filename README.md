# HybrisDroid

Open-source, lightweight, **per-app** Android runtime for Sailfish OS (`libhybris`) devices.

Instead of downloading a duplicate `system.img`/`vendor.img` or running an Android desktop inside a single window, HybrisDroid reuses the device's **already-installed Android partitions** inside a minimal headless LXC container with isolated `binderfs`, zero-copy `android_wlegl` Wayland surfaces, and native Sailfish OS bridges.

## Reference Device
- **Realme 10 Pro 5G** (`RMX3660` / `luigi`, Qualcomm SM6375)
- **Base OS:** LineageOS 21 (Android 14 `ap2a`) + Sailfish OS 5.1.0.11 (Pispala)

## Layout
- `container/` — LXC config, isolated `binderfs` helper (`puddlejumper`), minimal headless `init.rc`
- `hwc-wayland/` — Android 14 `IComposer@2.1` → `android_wlegl` Wayland bridge
- `bridges/` — PulseAudio, D-Bus notifications, `.desktop` app sync, intents, clipboard
- `profiles/` — Device-specific GPU/partition profiles (default: `luigi.conf`)
- `rpm/` — Sailfish OS RPM packaging spec

## Status
- [x] Chapter 1: Project & environment setup
- [x] Chapter 2: Isolated LXC container foundation *(verified live: `1.68 MiB` RAM, isolated `binderfs`, `0.257 ms` ping)*
- [ ] Chapter 3: Minimal headless Android 14 boot
- [ ] Chapter 4: Zero-copy graphics bridge (`hwc-wayland`)
- [ ] Chapter 5: Per-app Sailfish windows & covers
- [ ] Chapter 6: Essential host bridges (audio, notifications, storage, intents)
- [ ] Chapter 7: App store (`F-Droid` / `Aurora Store`), APK handler & optional `microG`
- [ ] Chapter 8: Camera & universal RPM packaging
- [ ] Chapter 9: Final verification checklist

## License
BSD-3-Clause (`LICENSE`).
