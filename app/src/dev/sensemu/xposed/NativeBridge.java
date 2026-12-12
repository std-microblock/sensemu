package dev.sensemu.xposed;

public final class NativeBridge {
    public static native boolean nativeInit(int port);

    public static native void nativeRegisterSensor(
        int handle,
        int type,
        float resolution,
        float maxRange,
        int reportingMode,
        String name,
        String vendor
    );

    public static native String nativeGetStatusJson();

    public static native void nativeOnTouchEvent(int action, float nx, float ny);

    public static native void nativeSetTouchDevice(int deviceId, String name);
}
