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
    private static final float PANEL_W = 1080.0f;
    private static final float PANEL_H = 2400.0f;
    private Object inputManager;
    private Method injectMethod;
    private Object windowManager;
    private Method getRotationMethod;
    private int cachedRotation = 0;
    private long lastRotationCheckMs = 0;
    private int eventCount = 0;
    private final LinkedHashMap<Integer, Pointer> active = new LinkedHashMap<>();
    private long downTimeMs = 0;

    private HybrisDroidInput() {}

    private boolean ensureInputManager() {
        if (inputManager != null && injectMethod != null) return true;
        try {
            Class<?> cls = Class.forName("android.hardware.input.InputManagerGlobal");
            Method getInst = cls.getMethod("getInstance");
            Object inst = getInst.invoke(null);
            if (inst == null) return false;
            Method inj = cls.getMethod("injectInputEvent", android.view.InputEvent.class, int.class);
            inputManager = inst;
            injectMethod = inj;
            Log.i(TAG, "Connected to InputManagerGlobal");
            return true;
        } catch (Throwable t) {
            Log.e(TAG, "ensureInputManager failed: " + t);
            return false;
        }
    }

    private int getDisplayRotation() {
        long now = SystemClock.uptimeMillis();
        if (now - lastRotationCheckMs < 200) return cachedRotation;
        lastRotationCheckMs = now;
        try {
            if (windowManager == null || getRotationMethod == null) {
                Class<?> smCls = Class.forName("android.os.ServiceManager");
                Object binder = smCls.getMethod("getService", String.class).invoke(null, "window");
                if (binder == null) return cachedRotation;
                Class<?> stubCls = Class.forName("android.view.IWindowManager$Stub");
                windowManager = stubCls.getMethod("asInterface", Class.forName("android.os.IBinder")).invoke(null, binder);
                if (windowManager == null) return cachedRotation;
                getRotationMethod = windowManager.getClass().getMethod("getDefaultDisplayRotation");
            }
            Object r = getRotationMethod.invoke(windowManager);
            if (r instanceof Integer) {
                int rot = (Integer) r;
                if (rot != cachedRotation) {
                    cachedRotation = rot;
                    Log.i(TAG, "display rotation -> " + rot);
                }
            }
        } catch (Throwable t) {
            // Keep last known rotation on transient lookup failure
        }
        return cachedRotation;
    }

    private void inject(int action, long eventTimeMs, int actionIndex) {
        int count = active.size();
        if (count == 0) return;
        int rot = getDisplayRotation();

        MotionEvent.PointerProperties[] props = new MotionEvent.PointerProperties[count];
        MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[count];
        int i = 0;
        for (Pointer p : active.values()) {
            MotionEvent.PointerProperties pp = new MotionEvent.PointerProperties();
            pp.id = p.slot; // Android requires pointer ID in [0, 31]; Lipstick sends monotonic IDs!
            pp.toolType = MotionEvent.TOOL_TYPE_FINGER;
            props[i] = pp;

            MotionEvent.PointerCoords pc = new MotionEvent.PointerCoords();
            switch (rot) {
                case 1: // ROTATION_90 (top edge on left)
                    pc.x = p.y;
                    pc.y = PANEL_W - p.x;
                    break;
                case 2: // ROTATION_180 (reverse portrait)
                    pc.x = PANEL_W - p.x;
                    pc.y = PANEL_H - p.y;
                    break;
                case 3: // ROTATION_270 (top edge on right)
                    pc.x = PANEL_H - p.y;
                    pc.y = p.x;
                    break;
                default: // ROTATION_0 (portrait)
                    pc.x = p.x;
                    pc.y = p.y;
                    break;
            }
            pc.pressure = 1.0f;
            pc.size = 1.0f;
            coords[i] = pc;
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
        if (!ensureInputManager()) return;
        try {
            injectMethod.invoke(inputManager, ev, INJECT_MODE_ASYNC);
            if (++eventCount <= 5 || eventCount % 100 == 0) {
                Log.i(TAG, "injected #" + eventCount + " action=" + action + " count=" + count);
            }
        } catch (Throwable t) {
            Log.e(TAG, "inject failed: " + t);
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
        if (!ensureInputManager()) return;
        long now = SystemClock.uptimeMillis();
        KeyEvent down = new KeyEvent(now, now, KeyEvent.ACTION_DOWN, keyCode, 0,
                0, -1, 0, 0, InputDevice.SOURCE_KEYBOARD);
        KeyEvent up = new KeyEvent(now, now, KeyEvent.ACTION_UP, keyCode, 0,
                0, -1, 0, 0, InputDevice.SOURCE_KEYBOARD);
        try {
            injectMethod.invoke(inputManager, down, INJECT_MODE_ASYNC);
            injectMethod.invoke(inputManager, up, INJECT_MODE_ASYNC);
            Log.i(TAG, "injected keyCode=" + keyCode);
        } catch (Throwable t) {
            Log.e(TAG, "injectKey failed: " + t);
        }
    }

    private void handlePacket(int type, int id, float x, float y) {
        long now = SystemClock.uptimeMillis();
        switch (type) {
            case TYPE_KEY: {
                injectKey(id);
                break;
            }
            case TYPE_DOWN: {
                int slot = allocSlot();
                if (active.isEmpty()) {
                    downTimeMs = now;
                    active.put(id, new Pointer(id, slot, x, y));
                    inject(MotionEvent.ACTION_DOWN, now, 0);
                } else {
                    active.put(id, new Pointer(id, slot, x, y));
                    inject(MotionEvent.ACTION_POINTER_DOWN, now, indexOf(id));
                }
                break;
            }
            case TYPE_MOTION: {
                Pointer p = active.get(id);
                if (p != null) {
                    p.x = x;
                    p.y = y;
                    inject(MotionEvent.ACTION_MOVE, now, 0);
                }
                break;
            }
            case TYPE_UP: {
                int idx = indexOf(id);
                if (idx >= 0) {
                    if (active.size() == 1) {
                        inject(MotionEvent.ACTION_UP, now, 0);
                    } else {
                        inject(MotionEvent.ACTION_POINTER_UP, now, idx);
                    }
                    active.remove(id);
                }
                break;
            }
            case TYPE_CANCEL: {
                if (!active.isEmpty()) {
                    inject(MotionEvent.ACTION_CANCEL, now, 0);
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
                buf.getInt(); // time_ms (we use Android uptimeMillis for InputFlinger)
                float x = buf.getFloat();
                float y = buf.getFloat();
                bridge.handlePacket(type, id, x, y);
            }
        }
    }
}
