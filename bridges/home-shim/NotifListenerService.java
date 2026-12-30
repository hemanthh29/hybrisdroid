package org.hybrisdroid.home;

import android.app.ActivityOptions;
import android.app.Notification;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.database.ContentObserver;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.service.notification.NotificationListenerService;
import android.service.notification.StatusBarNotification;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Headless NotificationListenerService for HybrisDroid.
 *
 * Replaces polling `dumpsys notification` with instant event delivery AND
 * stores each notification's live PendingIntent (contentIntent) so tapping
 * a notification banner on Sailfish OS jumps straight into the exact chat,
 * email, or thread instead of just opening the app launcher icon.
 */
public class NotifListenerService extends NotificationListenerService {
    private static final String TAG = "HybrisDroidNotif";
    private static final String SETTINGS_TAG = "HybrisDroidSettings";
    private static final String ACTION_OPEN = "org.hybrisdroid.home.OPEN_NOTIF";

    private ContentObserver accelRotObserver;
    private ContentObserver brightnessObserver;
    private ContentObserver brightnessModeObserver;
    private ContentObserver nightModeObserver;
    private ContentObserver timeFormatObserver;
    private WindowManager backWm;
    private View backPill;

    private static final AtomicInteger NEXT_ID = new AtomicInteger(1);
    private static final Map<String, PendingIntent> ID_TO_INTENT = new ConcurrentHashMap<>();
    private static final Map<String, String> KEY_TO_ID = new ConcurrentHashMap<>();

    private final BroadcastReceiver openReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            if (intent == null || !ACTION_OPEN.equals(intent.getAction())) return;
            String id = intent.getStringExtra("id");
            if (id == null) return;
            PendingIntent pi = ID_TO_INTENT.get(id);
            if (pi == null) {
                Log.w(TAG, "OPEN missing id=" + id);
                return;
            }
            try {
                if (Build.VERSION.SDK_INT >= 34) {
                    ActivityOptions opts = ActivityOptions.makeBasic();
                    // ActivityOptions.MODE_BACKGROUND_ACTIVITY_START_ALLOWED == 1
                    ActivityOptions.class.getMethod("setPendingIntentBackgroundActivityStartMode", int.class)
                        .invoke(opts, 1);
                    pi.send(context, 0, null, null, null, null, opts.toBundle());
                } else {
                    pi.send();
                }
                Log.i(TAG, "OPEN ok id=" + id);
            } catch (Throwable t) {
                Log.w(TAG, "OPEN fail id=" + id + ": " + t.getMessage());
            }
        }
    };

    @Override
    public void onCreate() {
        super.onCreate();
        IntentFilter filter = new IntentFilter(ACTION_OPEN);
        if (Build.VERSION.SDK_INT >= 33) {
            try {
                // Context.RECEIVER_EXPORTED == 2
                Context.class.getMethod("registerReceiver", BroadcastReceiver.class, IntentFilter.class, int.class)
                    .invoke(this, openReceiver, filter, 2);
            } catch (Throwable t) {
                registerReceiver(openReceiver, filter);
            }
        } else {
            registerReceiver(openReceiver, filter);
        }
        try {
            final ContentResolver cr = getContentResolver();
            final Handler mainHandler = new Handler(Looper.getMainLooper());
            accelRotObserver = new ContentObserver(mainHandler) {
                @Override
                public void onChange(boolean selfChange) {
                    emitRotationSetting(cr);
                }
            };
            cr.registerContentObserver(
                    Settings.System.getUriFor(Settings.System.ACCELEROMETER_ROTATION),
                    false, accelRotObserver);
            emitRotationSetting(cr);

            brightnessObserver = new ContentObserver(mainHandler) {
                @Override
                public void onChange(boolean selfChange) {
                    emitBrightness(cr);
                }
            };
            cr.registerContentObserver(
                    Settings.System.getUriFor(Settings.System.SCREEN_BRIGHTNESS),
                    false, brightnessObserver);

            brightnessModeObserver = new ContentObserver(mainHandler) {
                @Override
                public void onChange(boolean selfChange) {
                    emitBrightnessMode(cr);
                }
            };
            cr.registerContentObserver(
                    Settings.System.getUriFor(Settings.System.SCREEN_BRIGHTNESS_MODE),
                    false, brightnessModeObserver);

            nightModeObserver = new ContentObserver(mainHandler) {
                @Override
                public void onChange(boolean selfChange) {
                    emitNightMode(cr);
                }
            };
            cr.registerContentObserver(
                    Settings.Secure.getUriFor("ui_night_mode"),
                    false, nightModeObserver);

            timeFormatObserver = new ContentObserver(mainHandler) {
                @Override
                public void onChange(boolean selfChange) {
                    emitTimeFormat(cr);
                }
            };
            cr.registerContentObserver(
                    Settings.System.getUriFor(Settings.System.TIME_12_24),
                    false, timeFormatObserver);
        } catch (Throwable t) {
            Log.w(SETTINGS_TAG, "failed to register settings observers: " + t);
        }
        setupFloatingBackPill();
        Log.i(TAG, "READY");
    }

    private void setupFloatingBackPill() {
        new Handler(Looper.getMainLooper()).post(() -> {
            try {
                if (backPill != null || !Settings.canDrawOverlays(this)) return;
                backWm = (WindowManager) getSystemService(WINDOW_SERVICE);
                if (backWm == null) return;
                DisplayMetrics dm = getResources().getDisplayMetrics();
                final int sizePx = Math.round(40 * dm.density);
                final int marginPx = Math.round(10 * dm.density);

                TextView pill = new TextView(this);
                pill.setText("\u2039");
                pill.setTextColor(Color.WHITE);
                pill.setTextSize(26);
                pill.setGravity(Gravity.CENTER);
                pill.setIncludeFontPadding(false);
                pill.setPadding(0, 0, 0, Math.round(2 * dm.density));
                GradientDrawable bg = new GradientDrawable();
                bg.setShape(GradientDrawable.OVAL);
                bg.setColor(0x66000000);
                bg.setStroke(Math.max(1, Math.round(1 * dm.density)), 0x55FFFFFF);
                pill.setBackground(bg);

                final WindowManager.LayoutParams lp = new WindowManager.LayoutParams(
                        sizePx, sizePx,
                        WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                        WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                                | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                        PixelFormat.TRANSLUCENT);
                lp.gravity = Gravity.TOP | Gravity.START;
                lp.x = dm.widthPixels - sizePx - marginPx;
                lp.y = (int) (dm.heightPixels * 0.72f);

                pill.setOnTouchListener(new View.OnTouchListener() {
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
                                    backWm.updateViewLayout(v, lp);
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
                                    try { backWm.updateViewLayout(v, lp); } catch (Throwable ignored) {}
                                } else if (ev.getActionMasked() == MotionEvent.ACTION_UP && (ev.getEventTime() - downAt) < 500) {
                                    Log.i(SETTINGS_TAG, "BACK");
                                }
                                return true;
                        }
                        return false;
                    }
                });
                pill.setAlpha(0.75f);
                backWm.addView(pill, lp);
                backPill = pill;
                Log.i(SETTINGS_TAG, "floating back pill ready");
            } catch (Throwable t) {
                Log.w(SETTINGS_TAG, "floating back pill failed: " + t);
            }
        });
    }

    private static void emitRotationSetting(ContentResolver cr) {
        try {
            int accel = Settings.System.getInt(cr, Settings.System.ACCELEROMETER_ROTATION, 0);
            int urot = Settings.System.getInt(cr, Settings.System.USER_ROTATION, 0);
            Log.i(SETTINGS_TAG, "ACCEL:" + accel + ":" + urot);
        } catch (Throwable ignored) {}
    }

    private static void emitBrightness(ContentResolver cr) {
        try {
            int b = Settings.System.getInt(cr, Settings.System.SCREEN_BRIGHTNESS, -1);
            if (b >= 0) Log.i(SETTINGS_TAG, "BRIGHT:" + b);
        } catch (Throwable ignored) {}
    }

    private static void emitBrightnessMode(ContentResolver cr) {
        try {
            int m = Settings.System.getInt(cr, Settings.System.SCREEN_BRIGHTNESS_MODE, -1);
            if (m >= 0) Log.i(SETTINGS_TAG, "BMODE:" + m);
        } catch (Throwable ignored) {}
    }

    private static void emitNightMode(ContentResolver cr) {
        try {
            int n = Settings.Secure.getInt(cr, "ui_night_mode", -1);
            if (n == 1 || n == 2) Log.i(SETTINGS_TAG, "NIGHT:" + n);
        } catch (Throwable ignored) {}
    }

    private static void emitTimeFormat(ContentResolver cr) {
        try {
            String t = Settings.System.getString(cr, Settings.System.TIME_12_24);
            if ("12".equals(t) || "24".equals(t)) Log.i(SETTINGS_TAG, "TIME:" + t);
        } catch (Throwable ignored) {}
    }

    @Override
    public void onDestroy() {
        try {
            ContentResolver cr = getContentResolver();
            if (accelRotObserver != null) cr.unregisterContentObserver(accelRotObserver);
            if (brightnessObserver != null) cr.unregisterContentObserver(brightnessObserver);
            if (brightnessModeObserver != null) cr.unregisterContentObserver(brightnessModeObserver);
            if (nightModeObserver != null) cr.unregisterContentObserver(nightModeObserver);
            if (timeFormatObserver != null) cr.unregisterContentObserver(timeFormatObserver);
            accelRotObserver = null;
            brightnessObserver = null;
            brightnessModeObserver = null;
            nightModeObserver = null;
            timeFormatObserver = null;
        } catch (Throwable ignored) {}
        try {
            if (backPill != null && backWm != null) {
                backWm.removeView(backPill);
            }
        } catch (Throwable ignored) {}
        backPill = null;
        try {
            unregisterReceiver(openReceiver);
        } catch (Throwable ignored) {}
        super.onDestroy();
    }

    @Override
    public void onNotificationPosted(StatusBarNotification sbn) {
        if (sbn == null) return;
        Notification n = sbn.getNotification();
        if (n == null) return;
        if ((n.flags & Notification.FLAG_GROUP_SUMMARY) != 0) return;

        String pkg = sbn.getPackageName();
        String key = sbn.getKey();
        if (pkg == null || key == null) return;

        String ch = n.getChannelId();
        boolean hasCallActions = false;
        if (n.actions != null) {
            for (Notification.Action act : n.actions) {
                if (act == null || act.title == null) continue;
                String t = act.title.toString().toLowerCase();
                if (t.contains("answer") || t.contains("accept") || t.contains("decline") || t.contains("reject")) {
                    hasCallActions = true;
                    break;
                }
            }
        }
        boolean isCall = Notification.CATEGORY_CALL.equals(n.category)
            || n.fullScreenIntent != null
            || (ch != null && ch.toLowerCase().contains("voip"))
            || hasCallActions;

        Bundle extras = n.extras;
        CharSequence titleCs = extras != null ? extras.getCharSequence(Notification.EXTRA_TITLE) : null;
        CharSequence textCs = extras != null ? extras.getCharSequence(Notification.EXTRA_TEXT) : null;
        if (textCs == null && extras != null) {
            textCs = extras.getCharSequence(Notification.EXTRA_BIG_TEXT);
        }
        if (textCs == null) {
            textCs = n.tickerText;
        }
        String title = titleCs != null ? titleCs.toString().trim() : "";
        String text = textCs != null ? textCs.toString().trim() : "";
        if (!isCall && title.isEmpty() && text.isEmpty()) return;
        if (isCall && title.isEmpty()) title = "Incoming call";

        String id = KEY_TO_ID.get(key);
        if (id == null) {
            id = String.valueOf(NEXT_ID.getAndIncrement());
            KEY_TO_ID.put(key, id);
        }
        PendingIntent openPi = n.fullScreenIntent != null ? n.fullScreenIntent : n.contentIntent;
        if (openPi != null) {
            ID_TO_INTENT.put(id, openPi);
        }

        JSONArray actionsJson = new JSONArray();
        if (isCall && n.actions != null) {
            for (int i = 0; i < n.actions.length && i < 3; i++) {
                Notification.Action act = n.actions[i];
                if (act == null || act.actionIntent == null || act.title == null) continue;
                String aid = id + "_a" + i;
                ID_TO_INTENT.put(aid, act.actionIntent);
                try {
                    JSONObject ao = new JSONObject();
                    ao.put("id", aid);
                    ao.put("title", act.title.toString().trim());
                    actionsJson.put(ao);
                } catch (Throwable ignored) {}
            }
        }

        try {
            JSONObject obj = new JSONObject();
            obj.put("id", id);
            obj.put("pkg", pkg);
            obj.put("title", title);
            obj.put("text", text);
            obj.put("when", n.when);
            obj.put("has_intent", openPi != null);
            obj.put("is_call", isCall);
            if (actionsJson.length() > 0) {
                obj.put("actions", actionsJson);
            }
            Log.i(TAG, "POST " + obj.toString());
        } catch (Throwable t) {
            Log.w(TAG, "POST err: " + t.getMessage());
        }
    }

    @Override
    public void onNotificationRemoved(StatusBarNotification sbn) {
        if (sbn == null || sbn.getKey() == null) return;
        String id = KEY_TO_ID.remove(sbn.getKey());
        if (id != null) {
            ID_TO_INTENT.remove(id);
        }
    }
}
