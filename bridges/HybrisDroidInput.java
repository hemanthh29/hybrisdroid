/*
 * HybrisDroid Multi-Touch Wayland -> Android InputFlinger Bridge (Chapter 4)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Receives compact 20-byte touch datagrams from hybrisdroid-composer over
 * /dev/socket/hybrisdroid_input (zero /dev/uinput, zero host input exposure)
 * and injects MotionEvents directly into Android's InputManagerGlobal.
 */

import android.net.LocalSocketAddress;
import android.os.DeadObjectException;
import android.os.IBinder;
import android.os.SystemClock;
import android.system.Os;
import android.system.OsConstants;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.io.File;
import java.io.FileDescriptor;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.LinkedHashMap;
import java.util.Map;

public final class HybrisDroidInput {
    private static final String SOCKET_PATH = "/dev/socket/hybrisdroid_input";
    private static final int TYPE_DOWN = 0;
    private static final int TYPE_UP = 1;
    private static final int TYPE_MOTION = 2;
    private static final int TYPE_FRAME = 3;
    private static final int TYPE_CANCEL = 4;
    private static final int TYPE_KEY = 5;
    private static final int INJECT_MODE_ASYNC = 0;

    private static final class Pointer {
        final int wlId;
        final int slot;
        float x;
        float y;
        Pointer(int wlId, int slot, float x, float y) {
            this.wlId = wlId;
            this.slot = slot;
            this.x = x;
            this.y = y;
        }
    }

    private int allocSlot() {
        for (int s = 0; s < 16; s++) {
            boolean used = false;
            for (Pointer p : active.values()) {
                if (p.slot == s) { used = true; break; }
            }
            if (!used) return s;
        }
        return 0;
    }

    private static final String TAG = "hybrisdroid-input";
    private float panelW = 1080.0f;
    private float panelH = 2400.0f;
    private boolean panelSizeLoaded = false;
    private long wlTimeBaseMs = -1;
    private long androidTimeBaseMs = -1;
    private IBinder inputBinder;
    private Object inputManager;
    private Method injectMethod;
    private IBinder wmBinder;
    private Object windowManager;
    private Method getRotationMethod;
    private int cachedRotation = 0;
    private long lastRotationCheckMs = 0;
    private int eventCount = 0;
    // Smart edge-swipe -> KEYCODE_BACK (lower-half inward swipe; leaves upper edge for Sailfish peek)
    private boolean edgeCandidate = false;
    private boolean edgeFromLeft = false;
    private float edgeStartX = 0.0f;
    private float edgeStartY = 0.0f;
    private long edgeStartTimeMs = 0;
    private boolean edgeBackFired = false;
    private final LinkedHashMap<Integer, Pointer> active = new LinkedHashMap<>();
    private long downTimeMs = 0;
    // Reusable scratch arrays to avoid per-move allocations at 120 Hz
    private final MotionEvent.PointerProperties[][] propsPool = new MotionEvent.PointerProperties[17][];
    private final MotionEvent.PointerCoords[][] coordsPool = new MotionEvent.PointerCoords[17][];
    private final MotionEvent.PointerProperties[] propsScratch = new MotionEvent.PointerProperties[16];
    private final MotionEvent.PointerCoords[] coordsScratch = new MotionEvent.PointerCoords[16];

    private HybrisDroidInput() {
        for (int i = 0; i < 16; i++) {
            propsScratch[i] = new MotionEvent.PointerProperties();
            coordsScratch[i] = new MotionEvent.PointerCoords();
        }
        for (int n = 1; n <= 16; n++) {
            MotionEvent.PointerProperties[] pp = new MotionEvent.PointerProperties[n];
            MotionEvent.PointerCoords[] cc = new MotionEvent.PointerCoords[n];
            for (int i = 0; i < n; i++) {
                pp[i] = propsScratch[i];
                cc[i] = coordsScratch[i];
            }
            propsPool[n] = pp;
            coordsPool[n] = cc;
        }
    }

    private boolean ensureInputManager() {
        if (inputManager != null && injectMethod != null && inputBinder != null && inputBinder.isBinderAlive()) {
            return true;
        }
        inputBinder = null;
        inputManager = null;
        injectMethod = null;
        try {
            Class<?> smCls = Class.forName("android.os.ServiceManager");
            IBinder binder = (IBinder) smCls.getMethod("getService", String.class).invoke(null, "input");
            if (binder == null || !binder.isBinderAlive()) return false;
            Class<?> stubCls = Class.forName("android.hardware.input.IInputManager$Stub");
            Object im = stubCls.getMethod("asInterface", IBinder.class).invoke(null, binder);
            if (im == null) return false;
            Method inj = im.getClass().getMethod("injectInputEvent", android.view.InputEvent.class, int.class);
            inputBinder = binder;
            inputManager = im;
            injectMethod = inj;
            Log.i(TAG, "Connected to IInputManager service");
            return true;
        } catch (Throwable t) {
            Throwable cause = (t instanceof java.lang.reflect.InvocationTargetException && t.getCause() != null)
                    ? t.getCause() : t;
            Log.e(TAG, "ensureInputManager failed: " + cause);
            return false;
        }
    }

    private static boolean isDeadBinder(Throwable t) {
        Throwable cur = t;
        while (cur != null) {
            if (cur instanceof DeadObjectException) return true;
            cur = cur.getCause();
        }
        return false;
    }

    private boolean invokeInject(android.view.InputEvent ev, String label) {
        for (int attempt = 0; attempt < 2; attempt++) {
            if (!ensureInputManager()) return false;
            try {
                injectMethod.invoke(inputManager, ev, INJECT_MODE_ASYNC);
                return true;
            } catch (Throwable t) {
                Throwable cause = (t instanceof java.lang.reflect.InvocationTargetException && t.getCause() != null)
                        ? t.getCause() : t;
                if (attempt == 0 && (isDeadBinder(t) || inputBinder == null || !inputBinder.isBinderAlive())) {
                    Log.w(TAG, label + " binder died (" + cause + "), reconnecting");
                    inputBinder = null;
                    inputManager = null;
                    injectMethod = null;
                    continue;
                }
                Log.e(TAG, label + " failed: " + cause);
                return false;
            }
        }
        return false;
    }

    private int getDisplayRotation(boolean forceCheck) {
        long now = SystemClock.uptimeMillis();
        if (!forceCheck && now - lastRotationCheckMs < 2000) return cachedRotation;
        lastRotationCheckMs = now;
        try {
            if (windowManager == null || getRotationMethod == null || wmBinder == null || !wmBinder.isBinderAlive()) {
                wmBinder = null;
                windowManager = null;
                getRotationMethod = null;
                Class<?> smCls = Class.forName("android.os.ServiceManager");
                IBinder binder = (IBinder) smCls.getMethod("getService", String.class).invoke(null, "window");
                if (binder == null || !binder.isBinderAlive()) return cachedRotation;
                Class<?> stubCls = Class.forName("android.view.IWindowManager$Stub");
                windowManager = stubCls.getMethod("asInterface", IBinder.class).invoke(null, binder);
                if (windowManager == null) return cachedRotation;
                wmBinder = binder;
                getRotationMethod = windowManager.getClass().getMethod("getDefaultDisplayRotation");
            }
            Object r = getRotationMethod.invoke(windowManager);
            if (!panelSizeLoaded && windowManager != null) {
                try {
                    android.graphics.Point sz = new android.graphics.Point();
                    windowManager.getClass().getMethod("getBaseDisplaySize", int.class, android.graphics.Point.class)
                            .invoke(windowManager, 0, sz);
                    if (sz.x > 0 && sz.y > 0) {
                        panelW = sz.x;
                        panelH = sz.y;
                        panelSizeLoaded = true;
                        Log.i(TAG, "panel size -> " + sz.x + "x" + sz.y);
                    }
                } catch (Throwable ignored) {}
            }
            if (r instanceof Integer) {
                int rot = (Integer) r;
                if (rot != cachedRotation) {
                    cachedRotation = rot;
                    Log.i(TAG, "display rotation -> " + rot);
                }
            }
        } catch (Throwable t) {
            if (isDeadBinder(t)) {
                wmBinder = null;
                windowManager = null;
                getRotationMethod = null;
            }
        }
        return cachedRotation;
    }

    private void inject(int action, long eventTimeMs, int actionIndex) {
        int count = active.size();
        if (count == 0) return;
        if (count > 16) count = 16;
        // Only query display rotation binder IPC on finger down (or every 2s), never mid-drag.
        int rot = getDisplayRotation(action == MotionEvent.ACTION_DOWN);

        MotionEvent.PointerProperties[] props = propsPool[count];
        MotionEvent.PointerCoords[] coords = coordsPool[count];
        int i = 0;
        for (Pointer p : active.values()) {
            if (i >= count) break;
            MotionEvent.PointerProperties pp = props[i];
            pp.id = p.slot; // Android requires pointer ID in [0, 31]; Lipstick sends monotonic IDs!
            pp.toolType = MotionEvent.TOOL_TYPE_FINGER;

            MotionEvent.PointerCoords pc = coords[i];
            switch (rot) {
                case 1: // ROTATION_90 (top edge on left)
                    pc.x = p.y;
                    pc.y = panelW - p.x;
                    break;
                case 2: // ROTATION_180 (reverse portrait)
                    pc.x = panelW - p.x;
                    pc.y = panelH - p.y;
                    break;
                case 3: // ROTATION_270 (top edge on right)
                    pc.x = panelH - p.y;
                    pc.y = p.x;
                    break;
                default: // ROTATION_0 (portrait)
                    pc.x = p.x;
                    pc.y = p.y;
                    break;
            }
            pc.pressure = 1.0f;
            pc.size = 1.0f;
            i++;
        }

        int finalAction = action;
        if (action == MotionEvent.ACTION_POINTER_DOWN || action == MotionEvent.ACTION_POINTER_UP) {
            finalAction = action | (actionIndex << MotionEvent.ACTION_POINTER_INDEX_SHIFT);
        }

        MotionEvent ev = MotionEvent.obtain(
                downTimeMs, eventTimeMs, finalAction, count, props, coords,
                0 /* metaState */, 0 /* buttonState */, 1.0f /* xPrecision */, 1.0f /* yPrecision */,
                0 /* deviceId */, 0 /* edgeFlags */, InputDevice.SOURCE_TOUCHSCREEN, 0 /* flags */);
        try {
            if (invokeInject(ev, "inject")) {
                if (++eventCount <= 5 || eventCount % 1000 == 0) {
                    Log.i(TAG, "injected #" + eventCount + " action=" + action + " count=" + count);
                }
            }
        } finally {
            ev.recycle();
        }
    }

    private int indexOf(int id) {
        int idx = 0;
        for (Map.Entry<Integer, Pointer> e : active.entrySet()) {
            if (e.getKey() == id) return idx;
            idx++;
        }
        return -1;
    }

    private void injectKey(int keyCode) {
        long now = SystemClock.uptimeMillis();
        KeyEvent down = new KeyEvent(now, now, KeyEvent.ACTION_DOWN, keyCode, 0,
                0, -1, 0, 0, InputDevice.SOURCE_KEYBOARD);
        KeyEvent up = new KeyEvent(now, now, KeyEvent.ACTION_UP, keyCode, 0,
                0, -1, 0, 0, InputDevice.SOURCE_KEYBOARD);
        if (invokeInject(down, "injectKey(DOWN)") && invokeInject(up, "injectKey(UP)")) {
            Log.i(TAG, "injected keyCode=" + keyCode);
        }
    }

    private long mapEventTimeMs(long wlTimeMs, boolean resetBase) {
        long now = SystemClock.uptimeMillis();
        if (resetBase || wlTimeBaseMs < 0) {
            wlTimeBaseMs = wlTimeMs;
            androidTimeBaseMs = now;
            return now;
        }
        long delta = wlTimeMs - wlTimeBaseMs;
        if (delta < 0 || delta > 10000) {
            wlTimeBaseMs = wlTimeMs;
            androidTimeBaseMs = now;
            return now;
        }
        long mapped = androidTimeBaseMs + delta;
        // Clamp to avoid jumping ahead of uptimeMillis or falling far behind
        if (mapped > now + 2) mapped = now;
        if (now - mapped > 250) mapped = now;
        return mapped;
    }

    private float activeDisplayW(int rot) {
        return (rot == 1 || rot == 3) ? panelH : panelW;
    }

    private float activeDisplayH(int rot) {
        return (rot == 1 || rot == 3) ? panelW : panelH;
    }

    private void handlePacket(int type, int id, long wlTimeMs, float x, float y) {
        switch (type) {
            case TYPE_KEY: {
                injectKey(id);
                break;
            }
            case TYPE_DOWN: {
                int slot = allocSlot();
                if (active.isEmpty()) {
                    long evTime = mapEventTimeMs(wlTimeMs, true);
                    downTimeMs = evTime;
                    int rot = getDisplayRotation(true);
                    float w = activeDisplayW(rot);
                    float h = activeDisplayH(rot);
                    float rx = (rot == 1) ? y : (rot == 2 ? panelW - x : (rot == 3 ? panelH - y : x));
                    float ry = (rot == 1) ? panelW - x : (rot == 2 ? panelH - y : (rot == 3 ? x : y));
                    float edgeZone = Math.max(48.0f, w * 0.055f);
                    edgeBackFired = false;
                    edgeStartX = rx;
                    edgeStartY = ry;
                    edgeStartTimeMs = evTime;
                    if (ry >= h * 0.45f && rx <= edgeZone) {
                        edgeCandidate = true;
                        edgeFromLeft = true;
                    } else if (ry >= h * 0.45f && rx >= w - edgeZone) {
                        edgeCandidate = true;
                        edgeFromLeft = false;
                    } else {
                        edgeCandidate = false;
                    }
                    active.put(id, new Pointer(id, slot, x, y));
                    inject(MotionEvent.ACTION_DOWN, evTime, 0);
                } else {
                    edgeCandidate = false;
                    long evTime = mapEventTimeMs(wlTimeMs, false);
                    active.put(id, new Pointer(id, slot, x, y));
                    inject(MotionEvent.ACTION_POINTER_DOWN, evTime, indexOf(id));
                }
                break;
            }
            case TYPE_MOTION: {
                Pointer p = active.get(id);
                if (p != null) {
                    p.x = x;
                    p.y = y;
                    long evTime = mapEventTimeMs(wlTimeMs, false);
                    if (edgeCandidate && !edgeBackFired && active.size() == 1) {
                        int rot = cachedRotation;
                        float w = activeDisplayW(rot);
                        float rx = (rot == 1) ? y : (rot == 2 ? panelW - x : (rot == 3 ? panelH - y : x));
                        float ry = (rot == 1) ? panelW - x : (rot == 2 ? panelH - y : (rot == 3 ? x : y));
                        float dx = edgeFromLeft ? (rx - edgeStartX) : (edgeStartX - rx);
                        float dy = Math.abs(ry - edgeStartY);
                        long dt = evTime - edgeStartTimeMs;
                        float trigger = Math.max(80.0f, w * 0.09f);
                        if (dt > 450 || dy > trigger * 0.9f || dx < -24.0f) {
                            edgeCandidate = false;
                        } else if (dx >= trigger && dy < dx * 0.65f) {
                            edgeBackFired = true;
                            edgeCandidate = false;
                            inject(MotionEvent.ACTION_CANCEL, evTime, 0);
                            injectKey(KeyEvent.KEYCODE_BACK);
                            Log.i(TAG, "edge-swipe BACK (" + (edgeFromLeft ? "left" : "right") + ")");
                            break;
                        }
                    }
                    if (!edgeBackFired) {
                        inject(MotionEvent.ACTION_MOVE, evTime, 0);
                    }
                }
                break;
            }
            case TYPE_UP: {
                int idx = indexOf(id);
                if (idx >= 0) {
                    if (edgeBackFired && active.size() == 1) {
                        edgeBackFired = false;
                        edgeCandidate = false;
                        active.remove(id);
                        break;
                    }
                    long evTime = mapEventTimeMs(wlTimeMs, false);
                    if (active.size() == 1) {
                        edgeCandidate = false;
                        inject(MotionEvent.ACTION_UP, evTime, 0);
                    } else {
                        inject(MotionEvent.ACTION_POINTER_UP, evTime, idx);
                    }
                    active.remove(id);
                }
                break;
            }
            case TYPE_CANCEL: {
                edgeCandidate = false;
                edgeBackFired = false;
                if (!active.isEmpty()) {
                    inject(MotionEvent.ACTION_CANCEL, mapEventTimeMs(wlTimeMs, false), 0);
                    active.clear();
                }
                break;
            }
            case TYPE_FRAME:
            default:
                break;
        }
    }

    public static void main(String[] args) throws Exception {
        File sockFile = new File(SOCKET_PATH);
        if (sockFile.exists()) sockFile.delete();

        FileDescriptor fd = Os.socket(OsConstants.AF_UNIX, OsConstants.SOCK_DGRAM, 0);
        // Use LocalSocketAddress helper? Use android.net.LocalServerSocket? No, Os.bind(UnixSocketAddress) works directly!
        Class<?> addrCls = Class.forName("android.system.UnixSocketAddress");
        Object sockAddr = addrCls.getMethod("createFileSystem", String.class).invoke(null, SOCKET_PATH);
        Method bindMethod = Os.class.getMethod("bind", FileDescriptor.class, java.net.SocketAddress.class);
        bindMethod.invoke(null, fd, sockAddr);
        Os.chmod(SOCKET_PATH, 0660);

        Log.i(TAG, "listening on " + SOCKET_PATH);
        HybrisDroidInput bridge = new HybrisDroidInput();

        byte[] raw = new byte[20];
        ByteBuffer buf = ByteBuffer.wrap(raw).order(ByteOrder.LITTLE_ENDIAN);
        while (true) {
            int n = Os.read(fd, raw, 0, raw.length);
            if (n >= 20) {
                buf.position(0);
                int type = buf.getInt();
                int id = buf.getInt();
                long wlTimeMs = Integer.toUnsignedLong(buf.getInt());
                float x = buf.getFloat();
                float y = buf.getFloat();
                bridge.handlePacket(type, id, wlTimeMs, x, y);
            }
        }
    }
}
