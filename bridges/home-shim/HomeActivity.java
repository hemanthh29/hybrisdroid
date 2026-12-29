package org.hybrisdroid.home;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.util.Log;

/**
 * Headless HOME shim for HybrisDroid.
 *
 * Replaces com.android.settings/.FallbackHome ("Phone is starting...") so
 * whenever Android returns to HOME (e.g., pressing Home or closing the last
 * app), hybrisdroid-watcher hides the Android Wayland surface and drops the
 * user straight back to Sailfish OS's native home screen.
 */
public class HomeActivity extends Activity {
    private static final String TAG = "HybrisDroidHome";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        Log.i(TAG, "HOME");
        moveTaskToBack(true);
        finish();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        Log.i(TAG, "HOME");
        moveTaskToBack(true);
        finish();
    }
}
