package org.rbblitz.android;

import android.content.Intent;
import android.os.Bundle;

import org.libsdl.app.SDLActivity;

import java.io.File;

public final class BlitzActivity extends SDLActivity {
    static final String INITIAL_VERSION = "org.rbblitz.android.INITIAL_VERSION";
    static boolean running;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        running = true;
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        running = false;
    }

    @SuppressWarnings("unused") // Called from the guest Manage Songs action.
    void openSongImporter() {
        runOnUiThread(() -> {
            if (!isFinishing() && !isDestroyed()) startActivity(new Intent(this, SongImportActivity.class));
        });
    }

    @Override
    protected String[] getLibraries() {
        return new String[]{"SDL3", "rb_blitz"};
    }

    @Override
    protected String getMainSharedObject() {
        // The Android linker can resolve APK-mapped libraries by SONAME.
        return "librb_blitz.so";
    }

    @Override
    protected String[] getArguments() {
        return new String[]{
            "--android-game-root=" + new File(getFilesDir(), "game"),
            "--android-user-root=" + new File(getFilesDir(), "user"),
            "--android-cache-root=" + new File(getCacheDir(), "runtime"),
            "--android-resource-root=" + new File(getFilesDir(), "resources"),
            "--android-initial-version=" + ("ultimate".equals(getIntent().getStringExtra(INITIAL_VERSION))
                ? "ultimate" : "retail"),
        };
    }
}
