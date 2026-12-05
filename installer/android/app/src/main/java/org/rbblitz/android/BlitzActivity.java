package org.rbblitz.android;

import android.content.ContentValues;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.provider.MediaStore;
import android.util.Log;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.IOException;
import java.io.OutputStream;

public final class BlitzActivity extends SDLActivity {
    static final String INITIAL_VERSION = "org.rbblitz.android.INITIAL_VERSION";
    static final String COMPLETED_SETUP = "org.rbblitz.android.COMPLETED_SETUP";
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

    @SuppressWarnings("unused") // Called on the guest thread after capturing results.
    boolean saveResultsScreenshot(byte[] png, String filename) {
        var resolver = getContentResolver();
        var values = new ContentValues();
        values.put(MediaStore.Images.Media.DISPLAY_NAME, filename);
        values.put(MediaStore.Images.Media.MIME_TYPE, "image/png");
        values.put(MediaStore.Images.Media.RELATIVE_PATH, Environment.DIRECTORY_PICTURES + "/Screenshots");
        values.put(MediaStore.Images.Media.IS_PENDING, 1);
        Uri screenshot = null;
        try {
            screenshot = resolver.insert(MediaStore.Images.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY),
                    values);
            if (screenshot == null) return false;
            try (OutputStream stream = resolver.openOutputStream(screenshot)) {
                if (stream == null) throw new IOException("Could not open the screenshot for writing");
                stream.write(png);
            }
            values.clear();
            values.put(MediaStore.Images.Media.IS_PENDING, 0);
            if (resolver.update(screenshot, values, null, null) == 1) return true;
            throw new IOException("Could not publish the screenshot");
        } catch (IOException | RuntimeException error) {
            Log.e("BlitzActivity", "Could not save results screenshot", error);
            if (screenshot != null) {
                try {
                    resolver.delete(screenshot, null, null);
                } catch (RuntimeException cleanupError) {
                    Log.w("BlitzActivity", "Could not remove incomplete screenshot", cleanupError);
                }
            }
            return false;
        }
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
            "--android-completed-setup=" + getIntent().getBooleanExtra(COMPLETED_SETUP, false),
        };
    }
}
