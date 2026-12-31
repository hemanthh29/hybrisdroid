package org.hybrisdroid.home;

import android.app.ActivityOptions;
import android.app.Notification;
import android.app.Person;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.database.ContentObserver;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.service.notification.NotificationListenerService;
import android.service.notification.StatusBarNotification;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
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
        Log.i(TAG, "READY");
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
            unregisterReceiver(openReceiver);
        } catch (Throwable ignored) {}
        super.onDestroy();
    }

    @Override
    public void onNotificationPosted(StatusBarNotification sbn) {
        if (sbn == null) return;
        Notification n = sbn.getNotification();
        if (n == null) return;

        String pkg = sbn.getPackageName();
        String key = sbn.getKey();
        if (pkg == null || key == null) return;

        String ch = n.getChannelId();
        String chLow = ch != null ? ch.toLowerCase() : "";
        boolean hasCallActions = false;
        if (n.actions != null) {
            for (Notification.Action act : n.actions) {
                if (act == null || act.title == null) continue;
                String t = act.title.toString().toLowerCase();
                if (t.contains("answer") || t.contains("accept") || t.contains("decline")
                        || t.contains("reject") || t.contains("hang up")) {
                    hasCallActions = true;
                    break;
                }
            }
        }
        boolean isRinging = (n.flags & Notification.FLAG_INSISTENT) != 0;
        boolean isCall = Notification.CATEGORY_CALL.equals(n.category)
            || n.fullScreenIntent != null
            || isRinging
            || chLow.contains("voip")
            || chLow.contains("call")
            || hasCallActions;

        // Ended/missed calls on some apps still carry CATEGORY_CALL and the call channel
        // (with FLAG_AUTO_CANCEL and no ongoing/insistent/fullScreenIntent). Treat those
        // as normal missed-call notifications so they don't re-trigger call banners/unlock raise.
        if (isCall
                && (n.flags & Notification.FLAG_AUTO_CANCEL) != 0
                && (n.flags & (Notification.FLAG_ONGOING_EVENT | Notification.FLAG_INSISTENT)) == 0
                && n.fullScreenIntent == null) {
            isCall = false;
        }

        if (!isCall && (n.flags & Notification.FLAG_GROUP_SUMMARY) != 0) return;
        if (isCall) {
            Log.i(TAG, "CALL_SEEN pkg=" + pkg + " ch=" + chLow
                    + " cat=" + n.category + " flags=0x" + Integer.toHexString(n.flags)
                    + " fsi=" + (n.fullScreenIntent != null));
        }

        // Skip silent ongoing / foreground-service status notifications
        // (e.g. "Checking for new messages", sync/backup progress) unless it's a call.
        if (!isCall && (n.flags & (Notification.FLAG_ONGOING_EVENT | Notification.FLAG_FOREGROUND_SERVICE)) != 0) {
            // Also guard against calling apps that post incoming call alerts as ongoing
            // without setting CATEGORY_CALL or a 'call' channel ID.
            Bundle ex = n.extras;
            CharSequence tx = ex != null ? ex.getCharSequence(Notification.EXTRA_TEXT) : null;
            String txLow = tx != null ? tx.toString().toLowerCase() : "";
            CharSequence ti = ex != null ? ex.getCharSequence(Notification.EXTRA_TITLE) : null;
            String tiLow = ti != null ? ti.toString().toLowerCase() : "";
            boolean looksLikeCall = txLow.contains("ringing") || txLow.contains("incoming call")
                || txLow.contains("video call") || txLow.contains("voice call")
                || tiLow.contains("incoming call");
            if (!looksLikeCall) {
                return;
            }
            isCall = true;
        }

        Bundle extras = n.extras;
        CharSequence titleCs = extras != null ? extras.getCharSequence(Notification.EXTRA_TITLE) : null;
        if (isCall && extras != null) {
            try {
                Object obj = extras.getParcelable(Notification.EXTRA_CALL_PERSON);
                if (obj instanceof Person) {
                    CharSequence pn = ((Person) obj).getName();
                    if (pn != null && pn.toString().trim().length() > 0) {
                        titleCs = pn;
                    }
                }
            } catch (Throwable ignored) {}
        }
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
            boolean isVideo = false;
            if (isCall && extras != null) {
                isVideo = extras.getBoolean("android.callIsVideo", false);
                if (!isVideo && text != null) {
                    isVideo = text.toLowerCase().contains("video");
                }
            }
            JSONObject obj = new JSONObject();
            obj.put("id", id);
            obj.put("pkg", pkg);
            obj.put("title", title);
            obj.put("text", text);
            obj.put("when", n.when);
            obj.put("has_intent", openPi != null);
            obj.put("is_call", isCall);
            if (isCall) {
                obj.put("is_video", isVideo);
            }
            if (actionsJson.length() > 0) {
                obj.put("actions", actionsJson);
            }
            // Send full payload over org.hybrisdroid.home's private 0600 Unix socket
            // (never write notification title/text to shared Android logcat).
            boolean sent = sendPrivateNotif(obj.toString());
            Log.i(TAG, "POST id=" + id + " pkg=" + pkg + " call=" + isCall + " sock=" + sent);
        } catch (Throwable t) {
            Log.w(TAG, "POST err: " + t.getMessage());
        }
    }

    private boolean sendPrivateNotif(String payload) {
        String sockPath = getFilesDir().getAbsolutePath() + "/notif.sock";
        try (LocalSocket sock = new LocalSocket()) {
            sock.connect(new LocalSocketAddress(sockPath, LocalSocketAddress.Namespace.FILESYSTEM));
            OutputStream out = sock.getOutputStream();
            out.write((payload + "\n").getBytes(StandardCharsets.UTF_8));
            out.flush();
            return true;
        } catch (Throwable t) {
            Log.w(TAG, "notif.sock send failed: " + t.getMessage());
            return false;
        }
    }

    @Override
    public void onNotificationRemoved(StatusBarNotification sbn) {
        if (sbn == null || sbn.getKey() == null) return;
        String id = KEY_TO_ID.remove(sbn.getKey());
        if (id != null) {
            ID_TO_INTENT.remove(id);
            Notification n = sbn.getNotification();
            boolean isCall = n != null && Notification.CATEGORY_CALL.equals(n.category);
            if (isCall) {
                try {
                    JSONObject obj = new JSONObject();
                    obj.put("ev", "removed");
                    obj.put("id", id);
                    obj.put("pkg", sbn.getPackageName() != null ? sbn.getPackageName() : "");
                    obj.put("is_call", true);
                    sendPrivateNotif(obj.toString());
                    Log.i(TAG, "CALL_REMOVED id=" + id + " pkg=" + sbn.getPackageName());
                } catch (Throwable t) {
                    Log.w(TAG, "CALL_REMOVED err: " + t.getMessage());
                }
            }
        }
    }
}
