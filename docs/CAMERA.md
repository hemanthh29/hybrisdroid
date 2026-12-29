# Camera HAL Arbitration (Chapter 9)

On `libhybris` Qualcomm devices (such as `luigi` / SM6375), the V4L2 camera
nodes (`/dev/video*`, `/dev/v4l-subdev*`) and `camera.provider@2.4` are
**exclusive** to a single process. On Sailfish OS, the host owns:

```
/vendor/bin/hw/android.hardware.camera.provider@2.4-service_64
```

Starting a second `camera.provider@2.4` inside the HybrisDroid LXC container
would conflict with Sailfish's host provider and break `jolla-camera`.

## Safe Default in v0.9.0
- `/dev/video*` and `media.camera` remain **hidden** from the Android container
  (verified by `hybrisdroid-security-audit` 16/16 PASS).
- Use `bridges/hybrisdroid-camera status` to inspect active host camera holders
  and `bridges/hybrisdroid-camera check` before any experimental handoff.

## Future Full Camera Support
Proper per-frame camera sharing on Sailfish OS requires either:
1. A lightweight host proxy exposing a read-only virtual `ICameraProvider@2.4`
   over a container socket (forwarding frames only when Sailfish Camera is idle), or
2. Explicit stop/start handoff of host `camera.provider@2.4` (risks crashing
   prestarted `jolla-camera` / `jolla-camera-lockscreen` processes).
