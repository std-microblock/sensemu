package dev.sensemu.app;

public final class NativeVerifier {
    private static volatile boolean sLoaded = false;

    static {
        try {
            System.loadLibrary("sensemu_verify");
            sLoaded = true;
        } catch (Throwable ignored) {
            sLoaded = false;
        }
    }

    public static boolean isLoaded() {
        return sLoaded;
    }

    public static native void nativeStart();
    public static native void nativeStop();
    public static native String nativeSnapshotJson();
}
