/*
 * HybrisDroid Adaptive Icon & Label Exporter (Chapter 5)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Uses Android's own PackageManager.getApplicationIcon() inside app_process64
 * to render adaptive vector XML icons (LineageOS 21 / Android 14) to crisp
 * 192x192 PNGs for Sailfish OS .desktop entries.
 */

import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;
import android.os.Looper;

import java.io.File;
import java.io.FileOutputStream;
import java.lang.reflect.Method;
import java.util.List;

public final class HybrisDroidIcons {
    private static final int ICON_SIZE = 192;

    public static void main(String[] args) {
        String outDirPath = args.length > 0 ? args[0] : "/data/local/tmp/hybrisdroid_icons";
        File outDir = new File(outDirPath);
        if (!outDir.exists() && !outDir.mkdirs()) {
            System.err.println("hybrisdroid-icons: cannot create " + outDirPath);
            System.exit(1);
        }

        try {
            Looper.prepareMainLooper();
            Class<?> atCls = Class.forName("android.app.ActivityThread");
            Method sysMain = atCls.getMethod("systemMain");
            Object at = sysMain.invoke(null);
            Context ctx = (Context) atCls.getMethod("getSystemContext").invoke(at);
            PackageManager pm = ctx.getPackageManager();

            Intent q = new Intent(Intent.ACTION_MAIN);
            q.addCategory(Intent.CATEGORY_LAUNCHER);
            List<ResolveInfo> list = pm.queryIntentActivities(q, 0);

            int ok = 0;
            for (ResolveInfo ri : list) {
                if (ri.activityInfo == null) continue;
                String pkg = ri.activityInfo.packageName;
                String cls = ri.activityInfo.name;
                String label = String.valueOf(ri.loadLabel(pm)).replace("\n", " ").trim();
                try {
                    Drawable d = ri.loadIcon(pm);
                    if (d != null) {
                        Bitmap bmp = Bitmap.createBitmap(ICON_SIZE, ICON_SIZE, Bitmap.Config.ARGB_8888);
                        Canvas c = new Canvas(bmp);
                        d.setBounds(0, 0, ICON_SIZE, ICON_SIZE);
                        d.draw(c);
                        File png = new File(outDir, pkg + ".png");
                        try (FileOutputStream fos = new FileOutputStream(png)) {
                            bmp.compress(Bitmap.CompressFormat.PNG, 100, fos);
                        }
                        bmp.recycle();
                        png.setReadable(true, false);
                        System.out.println(pkg + "\t" + pkg + "/" + cls + "\t" + label + "\t" + png.getAbsolutePath());
                        ok++;
                    }
                } catch (Throwable t) {
                    System.err.println("hybrisdroid-icons: skip " + pkg + ": " + t);
                }
            }
            System.err.println("hybrisdroid-icons: exported " + ok + " icons to " + outDirPath);
        } catch (Throwable t) {
            t.printStackTrace();
            System.exit(1);
        }
    }
}
