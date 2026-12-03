package org.rbblitz.android;

final class NativeSetup {
    static {
        System.loadLibrary("blitz_setup");
    }

    static final int RETAIL = 0;
    static final int SKIP_ULTIMATE = 1;
    static final int LOCAL_ULTIMATE = 2;
    static final int DOWNLOAD_ULTIMATE = 3;

    private NativeSetup() {}

    static native String[] open(String destination);
    static native boolean validateSave(String path);
    static native String[] prepare(String destination, String source, int operation,
                                   SetupActivity.ImportJob job);
}
