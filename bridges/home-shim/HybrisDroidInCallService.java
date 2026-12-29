package org.hybrisdroid.home;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.Uri;
import android.os.Build;
import android.telecom.Call;
import android.telecom.InCallService;
import android.telecom.PhoneAccountHandle;
import android.telecom.VideoProfile;
import android.util.Log;

import org.json.JSONObject;

import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Standard Android Telecom InCallService bridge for HybrisDroid.
 *
 * Receives clean, app-agnostic RINGING/ACTIVE/DISCONNECTED events for
 * self-managed VoIP calls (WhatsApp, Telegram, Signal, Discord, etc.)
 * and accepts ANSWER/DECLINE/HANGUP commands from Sailfish OS.
 */
public class HybrisDroidInCallService extends InCallService {
    private static final String TAG = "HybrisDroidCall";
    private static final String ACTION_CMD = "org.hybrisdroid.home.CALL_CMD";

    private static final AtomicInteger NEXT_ID = new AtomicInteger(1);
    private static final Map<String, Call> CALLS = new ConcurrentHashMap<>();
    private static final Map<Call, String> CALL_IDS = new ConcurrentHashMap<>();

    private final Call.Callback callback = new Call.Callback() {
        @Override
        public void onStateChanged(Call call, int state) {
            emit("STATE", call, state);
        }
    };

    private final BroadcastReceiver cmdReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            if (intent == null || !ACTION_CMD.equals(intent.getAction())) return;
            String id = intent.getStringExtra("id");
            String cmd = intent.getStringExtra("cmd");
            if (id == null || cmd == null) return;
            Call call = CALLS.get(id);
            if (call == null) {
                Log.w(TAG, "CMD missing call id=" + id);
                return;
            }
            try {
                if ("answer".equals(cmd)) {
                    call.answer(VideoProfile.STATE_AUDIO_ONLY);
                } else if ("reject".equals(cmd) || "decline".equals(cmd)) {
                    call.reject(false, null);
                } else if ("disconnect".equals(cmd) || "hangup".equals(cmd)) {
                    call.disconnect();
                }
                Log.i(TAG, "CMD ok id=" + id + " cmd=" + cmd);
            } catch (Throwable t) {
                Log.w(TAG, "CMD fail id=" + id + " cmd=" + cmd + ": " + t.getMessage());
            }
        }
    };

    private static String stateName(int state) {
        switch (state) {
            case Call.STATE_RINGING: return "RINGING";
            case Call.STATE_ACTIVE: return "ACTIVE";
            case Call.STATE_HOLDING: return "HOLDING";
            case Call.STATE_DIALING: return "DIALING";
            case Call.STATE_CONNECTING: return "CONNECTING";
            case Call.STATE_DISCONNECTING: return "DISCONNECTING";
            case Call.STATE_DISCONNECTED: return "DISCONNECTED";
            default: return "UNKNOWN_" + state;
        }
    }

    private void emit(String ev, Call call, int state) {
        String id = CALL_IDS.get(call);
        if (id == null) return;
        String pkg = "";
        String caller = "";
        try {
            Call.Details d = call.getDetails();
            if (d != null) {
                PhoneAccountHandle pah = d.getAccountHandle();
                if (pah != null && pah.getComponentName() != null) {
                    pkg = pah.getComponentName().getPackageName();
                }
                if (d.getCallerDisplayName() != null && !d.getCallerDisplayName().isEmpty()) {
                    caller = d.getCallerDisplayName();
                } else if (d.getHandle() != null) {
                    Uri h = d.getHandle();
                    caller = h.getSchemeSpecificPart() != null ? h.getSchemeSpecificPart() : h.toString();
                }
            }
        } catch (Throwable ignored) {}
        try {
            JSONObject obj = new JSONObject();
            obj.put("ev", ev);
            obj.put("id", id);
            obj.put("pkg", pkg);
            obj.put("caller", caller);
            obj.put("state", stateName(state));
            Log.i(TAG, "EVENT " + obj.toString());
        } catch (Throwable t) {
            Log.w(TAG, "EVENT err: " + t.getMessage());
        }
    }

    @Override
    public void onCreate() {
        super.onCreate();
        IntentFilter f = new IntentFilter(ACTION_CMD);
        if (Build.VERSION.SDK_INT >= 33) {
            try {
                Context.class.getMethod("registerReceiver", BroadcastReceiver.class, IntentFilter.class, int.class)
                    .invoke(this, cmdReceiver, f, 2);
            } catch (Throwable t) {
                registerReceiver(cmdReceiver, f);
            }
        } else {
            registerReceiver(cmdReceiver, f);
        }
        Log.i(TAG, "READY");
    }

    @Override
    public void onDestroy() {
        try {
            unregisterReceiver(cmdReceiver);
        } catch (Throwable ignored) {}
        super.onDestroy();
    }

    @Override
    public void onCallAdded(Call call) {
        super.onCallAdded(call);
        if (call == null) return;
        String id = String.valueOf(NEXT_ID.getAndIncrement());
        CALLS.put(id, call);
        CALL_IDS.put(call, id);
        call.registerCallback(callback);
        emit("ADDED", call, call.getState());
    }

    @Override
    public void onCallRemoved(Call call) {
        super.onCallRemoved(call);
        if (call == null) return;
        emit("REMOVED", call, Call.STATE_DISCONNECTED);
        call.unregisterCallback(callback);
        String id = CALL_IDS.remove(call);
        if (id != null) {
            CALLS.remove(id);
        }
    }
}
