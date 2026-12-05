package org.rbblitz.android;

import java.nio.charset.StandardCharsets;

final class NativeSetup {
    static {
        System.loadLibrary("blitz_setup");
    }

    static final int RETAIL = 0;
    static final int SKIP_ULTIMATE = 1;
    static final int LOCAL_ULTIMATE = 2;
    static final int DOWNLOAD_ULTIMATE = 3;

    private NativeSetup() {}

    static String setupText(String key) {
        return text("recomp.setup." + key);
    }

    static String text(String key) {
        return new String(translation(key), StandardCharsets.UTF_8);
    }

    static native void setLocale(String languageTag);
    private static native byte[] translation(String key);
    static native String[] open(String destination);
    static native String probe(String source);
    static native boolean validateSave(String path);
    static native String[] prepare(String destination, String source, int operation,
                                   SetupActivity.ImportJob job);
}
