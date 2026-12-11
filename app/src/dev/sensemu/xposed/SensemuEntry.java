package dev.sensemu.xposed;

import android.content.Context;
import android.hardware.Sensor;
import android.hardware.SensorManager;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.Display;
import android.view.MotionEvent;
import android.view.WindowManager;

import java.io.File;
import java.lang.reflect.Method;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;

import de.robv.android.xposed.IXposedHookLoadPackage;
import de.robv.android.xposed.IXposedHookZygoteInit;
import de.robv.android.xposed.XC_MethodHook;
import de.robv.android.xposed.XposedBridge;
import de.robv.android.xposed.callbacks.XC_LoadPackage;

public final class SensemuEntry implements IXposedHookZygoteInit, IXposedHookLoadPackage {
    private static final String TAG = "sensemu";
    private static final int DEFAULT_PORT = 17920;
    private static final AtomicBoolean sInitialized = new AtomicBoolean(false);
    private static volatile String sModulePath = null;

    @Override
    public void initZygote(StartupParam startupParam) {
        sModulePath = startupParam.modulePath;
    }

    @Override
    public void handleLoadPackage(XC_LoadPackage.LoadPackageParam lpparam) {
        if (lpparam == null || !"android".equals(lpparam.packageName)) {
            return;
        }
        if (!sInitialized.compareAndSet(false, true)) {
            return;
        }

        try {
            loadNativeLib();
            boolean ok = NativeBridge.nativeInit(DEFAULT_PORT);
            log("initialized in system_server: ok=" + ok + " port=" + DEFAULT_PORT);
            installTouchMonitor(lpparam.classLoader);
            startSensorSyncThread();
        } catch (Throwable t) {
            log("init failed: " + Log.getStackTraceString(t));
        }
    }

    private static volatile float sScreenWidth = 1080.0f;
    private static volatile float sScreenHeight = 2400.0f;

    private static void installTouchMonitor(ClassLoader cl) {
        try {
            Class<?> pedClass = Class.forName("com.android.server.wm.PointerEventDispatcher", false, cl);
            XposedBridge.hookAllMethods(pedClass, "onInputEvent", new XC_MethodHook() {
                @Override
                protected void beforeHookedMethod(MethodHookParam param) {
                    if (param.args == null || param.args.length == 0) return;
                    if (!(param.args[0] instanceof MotionEvent)) return;
                    MotionEvent ev = (MotionEvent) param.args[0];
                    int action = ev.getActionMasked();
                    if (action != MotionEvent.ACTION_DOWN &&
                        action != MotionEvent.ACTION_MOVE &&
                        action != MotionEvent.ACTION_UP &&
                        action != MotionEvent.ACTION_CANCEL) {
                        return;
                    }
                    float w = sScreenWidth > 1.0f ? sScreenWidth : 1080.0f;
                    float h = sScreenHeight > 1.0f ? sScreenHeight : 2400.0f;
                    float nx = ev.getRawX() / w;
                    float ny = ev.getRawY() / h;
                    NativeBridge.nativeOnTouchEvent(action, nx, ny);
                }
            });
            log("installed system_server PointerEventDispatcher touch monitor");
        } catch (Throwable t) {
            log("PointerEventDispatcher hook warning (optional): " + t);
        }
    }

    private static void loadNativeLib() {
        try {
            System.loadLibrary("sensemu");
            return;
        } catch (Throwable ignored) {
        }
        if (sModulePath != null) {
            File apk = new File(sModulePath);
            File parent = apk.getParentFile();
            if (parent != null) {
                String[] candidates = new String[] {
                    new File(parent, "lib/arm64/libsensemu.so").getAbsolutePath(),
                    new File(parent, "lib/arm64-v8a/libsensemu.so").getAbsolutePath(),
                    sModulePath + "!/lib/arm64-v8a/libsensemu.so"
                };
                for (String path : candidates) {
                    try {
                        System.load(path);
                        log("loaded native lib from " + path);
                        return;
                    } catch (Throwable ignored) {
                    }
                }
            }
        }
        throw new UnsatisfiedLinkError("Unable to load libsensemu.so");
    }

    private static void startSensorSyncThread() {
        Thread t = new Thread(() -> {
            for (int attempt = 0; attempt < 60; attempt++) {
                try {
                    Thread.sleep(1000L);
                    Context ctx = resolveSystemContext();
                    if (ctx == null) continue;
                    try {
                        WindowManager wm = (WindowManager) ctx.getSystemService(Context.WINDOW_SERVICE);
                        Display disp = wm != null ? wm.getDefaultDisplay() : null;
                        if (disp != null) {
                            DisplayMetrics dm = new DisplayMetrics();
                            disp.getRealMetrics(dm);
                            if (dm.widthPixels > 0 && dm.heightPixels > 0) {
                                sScreenWidth = dm.widthPixels;
                                sScreenHeight = dm.heightPixels;
                            }
                        }
                    } catch (Throwable ignored) {
                    }
                    SensorManager sm = (SensorManager) ctx.getSystemService(Context.SENSOR_SERVICE);
                    if (sm == null) continue;
                    List<Sensor> sensors = sm.getSensorList(Sensor.TYPE_ALL);
                    if (sensors == null || sensors.isEmpty()) continue;

                    Method getHandle = Sensor.class.getDeclaredMethod("getHandle");
                    getHandle.setAccessible(true);
                    int count = 0;
                    for (Sensor s : sensors) {
                        int handle = (Integer) getHandle.invoke(s);
                        NativeBridge.nativeRegisterSensor(
                            handle,
                            s.getType(),
                            s.getResolution(),
                            s.getMaximumRange(),
                            s.getReportingMode(),
                            s.getName() != null ? s.getName() : "",
                            s.getVendor() != null ? s.getVendor() : ""
                        );
                        count++;
                    }
                    log("synced " + count + " hardware sensors to native engine");
                    return;
                } catch (Throwable err) {
                    if (attempt == 59) {
                        log("sensor sync failed: " + err);
                    }
                }
            }
        }, "sensemu-sync");
        t.setDaemon(true);
        t.start();
    }

    private static Context resolveSystemContext() {
        try {
            Class<?> atClass = Class.forName("android.app.ActivityThread");
            Object at = atClass.getMethod("currentActivityThread").invoke(null);
            if (at == null) return null;
            return (Context) atClass.getMethod("getSystemContext").invoke(at);
        } catch (Throwable ignored) {
            return null;
        }
    }

    private static void log(String msg) {
        Log.i(TAG, msg);
        try {
            XposedBridge.log("[sensemu] " + msg);
        } catch (Throwable ignored) {
        }
    }
}
