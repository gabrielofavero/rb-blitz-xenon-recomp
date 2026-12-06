package org.rbblitz.android;

import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Insets;
import android.hardware.display.DisplayManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.provider.MediaStore;
import android.util.Log;
import android.view.Display;
import android.view.SurfaceHolder;
import android.view.View;
import android.view.WindowInsets;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;

import java.io.File;
import java.io.IOException;
import java.io.OutputStream;

public final class BlitzActivity extends SDLActivity {
    static final String INITIAL_VERSION = "org.rbblitz.android.INITIAL_VERSION";
    static final String COMPLETED_SETUP = "org.rbblitz.android.COMPLETED_SETUP";
    static boolean running;
    private static long nextSurfaceGeneration;
    private GeometrySurface geometrySurface;
    private boolean resumed;

    private static native void publishWindowGeometry(long generation, boolean active, int quarterTurns,
            int width, int height, int left, int top, int right, int bottom);

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        running = true;
    }

    @Override
    protected SDLSurface createSDLSurface(Context context) {
        geometrySurface = new GeometrySurface(context);
        return geometrySurface;
    }

    @Override
    public void setOrientationBis(int width, int height, boolean resizable, String hint) {
        // The manifest's fullUser policy allows both landscape directions and honors rotation lock.
        // SDL's default derives a fixed orientation from non-resizable window dimensions.
    }

    @Override
    protected void onResume() {
        resumed = true;
        if (geometrySurface != null) geometrySurface.refreshGeometry();
        super.onResume();
    }

    @Override
    protected void onPause() {
        resumed = false;
        if (geometrySurface != null) geometrySurface.refreshGeometry();
        super.onPause();
    }

    @Override
    public void onConfigurationChanged(Configuration configuration) {
        super.onConfigurationChanged(configuration);
        if (geometrySurface != null) geometrySurface.refreshGeometry();
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        running = false;
    }

    private final class GeometrySurface extends SDLSurface implements DisplayManager.DisplayListener {
        private final DisplayManager displayManager;
        private long generation;
        private int surfaceWidth;
        private int surfaceHeight;
        private int insetsDisplayId = -1;
        private int insetsRotation = -1;
        private Insets safeInsets = Insets.NONE;

        GeometrySurface(Context context) {
            super(context);
            displayManager = context.getSystemService(DisplayManager.class);
        }

        @Override
        protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            displayManager.registerDisplayListener(this, null);
        }

        @Override
        protected void onDetachedFromWindow() {
            displayManager.unregisterDisplayListener(this);
            super.onDetachedFromWindow();
        }

        @Override
        public void surfaceCreated(SurfaceHolder holder) {
            if (geometrySurface != this || holder != getHolder()) return;
            generation = ++nextSurfaceGeneration;
            surfaceWidth = 0;
            surfaceHeight = 0;
            refreshGeometry();
            super.surfaceCreated(holder);
            requestApplyInsets();
        }

        @Override
        public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
            if (geometrySurface != this || holder != getHolder() || generation == 0) return;
            surfaceWidth = width;
            surfaceHeight = height;
            refreshGeometry();
            super.surfaceChanged(holder, format, width, height);
        }

        @Override
        public void surfaceDestroyed(SurfaceHolder holder) {
            if (geometrySurface != this || holder != getHolder() || generation == 0) return;
            publishWindowGeometry(generation, false, -1, 0, 0, 0, 0, 0, 0);
            generation = 0;
            insetsDisplayId = -1;
            insetsRotation = -1;
            super.surfaceDestroyed(holder);
        }

        @Override
        public WindowInsets onApplyWindowInsets(View view, WindowInsets insets) {
            Display display = getDisplay();
            if (display != null) {
                insetsDisplayId = display.getDisplayId();
                insetsRotation = display.getRotation();
                safeInsets = insets.getInsets(WindowInsets.Type.systemBars() |
                        WindowInsets.Type.systemGestures() | WindowInsets.Type.mandatorySystemGestures() |
                        WindowInsets.Type.tappableElement() | WindowInsets.Type.displayCutout() |
                        WindowInsets.Type.ime());
            }
            WindowInsets result = super.onApplyWindowInsets(view, insets);
            refreshGeometry();
            return result;
        }

        @Override
        public void onDisplayAdded(int displayId) {}

        @Override
        public void onDisplayRemoved(int displayId) {}

        @Override
        public void onDisplayChanged(int displayId) {
            Display display = getDisplay();
            if (display != null && display.getDisplayId() == displayId) refreshGeometry();
        }

        private void refreshGeometry() {
            if (geometrySurface != this || generation == 0) return;
            Display display = getDisplay();
            boolean active = resumed && display != null && getHolder().getSurface().isValid();
            int quarterTurns = -1;
            if (active && surfaceWidth > 0 && surfaceHeight > 0) {
                int rotation = display.getRotation();
                if (display.getDisplayId() != insetsDisplayId || rotation != insetsRotation) {
                    requestApplyInsets();
                } else {
                    Display.Mode mode = display.getMode();
                    boolean naturalLandscape = mode.getPhysicalWidth() > mode.getPhysicalHeight();
                    int orientation = (rotation + (naturalLandscape ? 1 : 0)) % 4;
                    boolean landscape = (orientation & 1) != 0;
                    // Resize and insets callbacks may arrive on either side of a rotation.
                    // A multi-window surface can intentionally have a different aspect from its display.
                    if (isInMultiWindowMode() || surfaceWidth == surfaceHeight ||
                            landscape == (surfaceWidth > surfaceHeight)) quarterTurns = orientation;
                }
            }
            publishWindowGeometry(generation, active, quarterTurns, surfaceWidth, surfaceHeight,
                    safeInsets.left, safeInsets.top, safeInsets.right, safeInsets.bottom);
        }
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
