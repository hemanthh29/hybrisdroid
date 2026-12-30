package org.hybrisdroid.home;

import android.accessibilityservice.AccessibilityService;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.graphics.drawable.GradientDrawable;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.view.accessibility.AccessibilityEvent;
import android.widget.TextView;

/**
 * Minimal AccessibilityService providing a translucent, draggable floating '<'
 * Back pill over Android apps using TYPE_ACCESSIBILITY_OVERLAY.
 *
 * Advantages over SYSTEM_ALERT_WINDOW / outer edge-swipe:
 *   - Zero "displaying over other apps" system notification
 *   - Zero extra Recents card
 *   - Zero conflict with Sailfish Lipstick edge peek / app grid gestures
 *   - Direct performGlobalAction(GLOBAL_ACTION_BACK) (no socket/logcat hop)
 */
public class HybrisDroidBackService extends AccessibilityService {
    private static final String TAG = "HybrisDroidBack";
    private WindowManager wm;
    private View pill;

    @Override
    protected void onServiceConnected() {
        super.onServiceConnected();
        if (pill != null) return;
        try {
            wm = (WindowManager) getSystemService(WINDOW_SERVICE);
            if (wm == null) return;
            DisplayMetrics dm = getResources().getDisplayMetrics();
            final int sizePx = Math.round(40 * dm.density);
            final int marginPx = Math.round(10 * dm.density);

            TextView tv = new TextView(this);
            tv.setText("\u2039");
            tv.setTextColor(Color.WHITE);
            tv.setTextSize(26);
            tv.setGravity(Gravity.CENTER);
            tv.setIncludeFontPadding(false);
            tv.setPadding(0, 0, 0, Math.round(2 * dm.density));
            GradientDrawable bg = new GradientDrawable();
            bg.setShape(GradientDrawable.OVAL);
            bg.setColor(0x66000000);
            bg.setStroke(Math.max(1, Math.round(1 * dm.density)), 0x55FFFFFF);
            tv.setBackground(bg);

            final WindowManager.LayoutParams lp = new WindowManager.LayoutParams(
                    sizePx, sizePx,
                    WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY,
                    WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                            | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                    PixelFormat.TRANSLUCENT);
            lp.gravity = Gravity.TOP | Gravity.START;
            lp.x = dm.widthPixels - sizePx - marginPx;
            lp.y = (int) (dm.heightPixels * 0.72f);

            tv.setOnTouchListener(new View.OnTouchListener() {
                private int startX, startY;
                private float rawX0, rawY0;
                private boolean dragging = false;
                private long downAt = 0;

                @Override
                public boolean onTouch(View v, MotionEvent ev) {
                    switch (ev.getActionMasked()) {
                        case MotionEvent.ACTION_DOWN:
                            startX = lp.x;
                            startY = lp.y;
                            rawX0 = ev.getRawX();
                            rawY0 = ev.getRawY();
                            dragging = false;
                            downAt = ev.getEventTime();
                            v.setAlpha(0.95f);
                            return true;
                        case MotionEvent.ACTION_MOVE: {
                            float dx = ev.getRawX() - rawX0;
                            float dy = ev.getRawY() - rawY0;
                            if (!dragging && (Math.abs(dx) > 12 || Math.abs(dy) > 12)) {
                                dragging = true;
                            }
                            if (dragging) {
                                DisplayMetrics m = getResources().getDisplayMetrics();
                                lp.x = Math.max(0, Math.min(m.widthPixels - sizePx, startX + Math.round(dx)));
                                lp.y = Math.max(100, Math.min(m.heightPixels - sizePx, startY + Math.round(dy)));
                                wm.updateViewLayout(v, lp);
                            }
                            return true;
                        }
                        case MotionEvent.ACTION_UP:
                        case MotionEvent.ACTION_CANCEL:
                            v.setAlpha(0.75f);
                            if (dragging) {
                                DisplayMetrics m = getResources().getDisplayMetrics();
                                int mid = m.widthPixels / 2;
                                lp.x = (lp.x + sizePx / 2 < mid) ? marginPx : (m.widthPixels - sizePx - marginPx);
                                try {
                                    wm.updateViewLayout(v, lp);
                                } catch (Throwable ignored) {}
                            } else if (ev.getActionMasked() == MotionEvent.ACTION_UP
                                    && (ev.getEventTime() - downAt) < 500) {
                                performGlobalAction(GLOBAL_ACTION_BACK);
                            }
                            return true;
                    }
                    return false;
                }
            });

            tv.setAlpha(0.75f);
            wm.addView(tv, lp);
            pill = tv;
            Log.i(TAG, "READY (TYPE_ACCESSIBILITY_OVERLAY)");
        } catch (Throwable t) {
            Log.w(TAG, "failed to attach back pill: " + t);
        }
    }

    @Override
    public void onAccessibilityEvent(AccessibilityEvent event) {
        // Deliberately unused: zero event sniffing.
    }

    @Override
    public void onInterrupt() {}

    private void removePill() {
        if (pill != null && wm != null) {
            try {
                wm.removeView(pill);
            } catch (Throwable ignored) {}
        }
        pill = null;
    }

    @Override
    public boolean onUnbind(android.content.Intent intent) {
        removePill();
        return super.onUnbind(intent);
    }

    @Override
    public void onDestroy() {
        removePill();
        super.onDestroy();
    }
}
