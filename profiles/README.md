# HybrisDroid Device Profiles

~95% of HybrisDroid is device-independent. Adding a new Sailfish OS `libhybris`
device (Snapdragon, MediaTek, or Unisoc) requires a single profile file at
`profiles/<codename>.conf`.

## Required Keys

| Key | Example (`luigi`) | Description |
|---|---|---|
| `DEVICE_CODENAME` | `luigi` | Sailfish / LineageOS device codename |
| `CONTAINER_ROOT` | `/home/.hybrisdroid` | Writable host root for LXC, overlays, and `/data` |
| `BRIDGE_IF` | `hybrisdroid0` | Isolated bridge interface name |
| `BRIDGE_IP` | `192.168.241.1` | Host bridge gateway IP |
| `PANEL_WIDTH` | `1080` | Physical panel width in pixels |
| `PANEL_HEIGHT` | `2400` | Physical panel height in pixels |
| `PANEL_DPI` | `391` | Android logical density (`wm density`) |
| `AUDIO_HAL_NAME` | `audio.primary.holi.so` | Vendor audio HAL filename to bind-mount HybrisDroid's PulseAudio bridge over |
| `BINDER_DEV` | `puddlejumper` | Isolated `/dev/binderfs` node for `servicemanager` |
| `VNDBINDER_DEV` | `vndpuddlejumper` | Isolated `/dev/binderfs` node for `vndservicemanager` |
| `HWBINDER_DEV` | `hwpuddlejumper` | Isolated `/dev/binderfs` node for `hwservicemanager` |

See `luigi.conf` for the reference Realme 10 Pro 5G (`SM6375`) profile.
