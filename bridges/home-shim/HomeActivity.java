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
        // Never call finish() on a CATEGORY_HOME activity or Android will
        // relaunch it in an infinite 100%-CPU loop!
    }

    @Override
    protected void onResume() {
        super.onResume();
        Log.i(TAG, "HOME");
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        Log.i(TAG, "HOME");
    }
}
