/*
 * HybrisDroid Android 14 IClipboard CLI Helper
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Reads or writes Android's primary text clipboard directly via
 * android.content.IClipboard (since AOSP 14 `cmd clipboard` has no shell impl).
 */

import android.content.ClipData;
import android.os.IBinder;

import java.io.FileWriter;
import java.lang.reflect.Method;

public final class HybrisDroidClipboard {
    private static final String CALLING_PKG = "com.android.shell";
    private static final int USER_ID = 0;

    private static Object getClipboardService() throws Exception {
        Class<?> smCls = Class.forName("android.os.ServiceManager");
        IBinder binder = (IBinder) smCls.getMethod("getService", String.class).invoke(null, "clipboard");
        if (binder == null) throw new IllegalStateException("clipboard service unavailable");
        Class<?> stubCls = Class.forName("android.content.IClipboard$Stub");
        return stubCls.getMethod("asInterface", IBinder.class).invoke(null, binder);
    }

    private static Method findMethod(Class<?> cls, String name, int minParams) {
        for (Method m : cls.getMethods()) {
            if (m.getName().equals(name) && m.getParameterCount() >= minParams) {
                return m;
            }
        }
        throw new NoSuchMethodError(name);
    }

    private static void emit(String outPath, String text) throws Exception {
        if (outPath != null) {
            try (FileWriter fw = new FileWriter(outPath)) {
                fw.write(text);
                fw.flush();
            }
        } else {
            System.out.print(text);
            System.out.flush();
        }
    }

    public static void main(String[] args) throws Exception {
        if (args.length < 1) {
            System.err.println("Usage: HybrisDroidClipboard [get [out_file]|set <text>]");
            System.exit(1);
        }
        Object cb = getClipboardService();
        String cmd = args[0];

        if ("get".equals(cmd)) {
            String outPath = args.length >= 2 ? args[1] : null;
            Method m = findMethod(cb.getClass(), "getPrimaryClip", 1);
            int pc = m.getParameterCount();
            Object res;
            if (pc == 5) {
                res = m.invoke(cb, CALLING_PKG, null, USER_ID, 0, false);
            } else if (pc == 4) {
                res = m.invoke(cb, CALLING_PKG, null, USER_ID, 0);
            } else if (pc == 3) {
                res = m.invoke(cb, CALLING_PKG, null, USER_ID);
            } else {
                res = m.invoke(cb, CALLING_PKG, USER_ID);
            }
            if (res instanceof ClipData) {
                ClipData cd = (ClipData) res;
                if (cd.getItemCount() > 0 && cd.getItemAt(0).getText() != null) {
                    emit(outPath, cd.getItemAt(0).getText().toString());
                    return;
                }
            }
            emit(outPath, "");
            return;
        }

        if ("set".equals(cmd) && args.length >= 2) {
            ClipData clip = ClipData.newPlainText("HybrisDroid", args[1]);
            Method m = findMethod(cb.getClass(), "setPrimaryClip", 2);
            int pc = m.getParameterCount();
            if (pc == 5) {
                m.invoke(cb, clip, CALLING_PKG, null, USER_ID, 0);
            } else if (pc == 4) {
                m.invoke(cb, clip, CALLING_PKG, null, USER_ID);
            } else {
                m.invoke(cb, clip, CALLING_PKG, USER_ID);
            }
            return;
        }

        System.err.println("Usage: HybrisDroidClipboard [get [out_file]|set <text>]");
        System.exit(1);
    }
}
