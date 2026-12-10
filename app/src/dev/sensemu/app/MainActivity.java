package dev.sensemu.app;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends Activity implements SensorEventListener {
    private static final String BASE_URL = "http://127.0.0.1:17920";

    private final Handler uiHandler = new Handler(Looper.getMainLooper());
    private final ExecutorService ioExec = Executors.newSingleThreadExecutor();

    private SensorManager sensorManager;
    private WaveformView waveformView;
    private TextView badgeView;
    private TextView telemetryView;
    private TextView verifyView;
    private Button stepModeBtn;
    private final List<Button> presetButtons = new ArrayList<>();
    private final String[] presetIds = new String[] {
        "passthrough", "handheld_browse", "handheld_walk", "desk_touch", "shake"
    };
    private final String[] presetLabels = new String[] {
        "Pass", "Browse", "Walk", "Desk", "Shake"
    };

    // Latest Java SensorManager values
    private final float[] jAcc = new float[3];
    private final float[] jGyro = new float[3];
    private final float[] jGrav = new float[3];
    private final float[] jLin = new float[3];
    private final float[] jMag = new float[3];
    private final float[] jRot = new float[4];
    private final float[] jAccUncal = new float[6];
    private float jLight = 0f;
    private float jProx = -1f;
    private long jAccCount = 0;

    // Rolling window for variance check
    private final float[] accNormHist = new float[64];
    private final float[] gyroNormHist = new float[64];
    private int histIdx = 0;
    private int histCount = 0;

    // Latest server status
    private volatile JSONObject lastStatus = null;
    private volatile String currentPreset = "passthrough";
    private volatile String currentStepMode = "passthrough";

    private final Runnable pollTask = new Runnable() {
        @Override
        public void run() {
            pollServerStatus();
            refreshTelemetry();
            uiHandler.postDelayed(this, 350);
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().setStatusBarColor(Color.parseColor("#0F172A"));
        sensorManager = (SensorManager) getSystemService(SENSOR_SERVICE);
        setContentView(buildUi());
    }

    @Override
    protected void onResume() {
        super.onResume();
        registerJavaSensors();
        if (NativeVerifier.isLoaded()) {
            NativeVerifier.nativeStart();
        }
        uiHandler.post(pollTask);
    }

    @Override
    protected void onPause() {
        super.onPause();
        uiHandler.removeCallbacks(pollTask);
        if (sensorManager != null) {
            sensorManager.unregisterListener(this);
        }
        if (NativeVerifier.isLoaded()) {
            NativeVerifier.nativeStop();
        }
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        ioExec.shutdownNow();
    }

    private View buildUi() {
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(Color.parseColor("#0F172A"));

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(16), dp(20), dp(16), dp(24));
        scroll.addView(root, new ViewGroup.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        // Header
        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        TextView title = new TextView(this);
        title.setText("sensemu");
        title.setTextColor(Color.WHITE);
        title.setTextSize(24f);
        title.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        header.addView(title, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        badgeView = new TextView(this);
        badgeView.setText("CONNECTING...");
        badgeView.setTextColor(Color.WHITE);
        badgeView.setTextSize(11f);
        badgeView.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        badgeView.setPadding(dp(10), dp(5), dp(10), dp(5));
        badgeView.setBackground(pillDrawable("#334155"));
        header.addView(badgeView);
        root.addView(header);

        TextView subtitle = new TextView(this);
        subtitle.setText("6-DoF System Sensor Emulator · Java + NDK + DirectChannel Verifier");
        subtitle.setTextColor(Color.parseColor("#94A3B8"));
        subtitle.setTextSize(12f);
        subtitle.setPadding(0, dp(4), 0, dp(12));
        root.addView(subtitle);

        // Preset row
        LinearLayout presetRow = new LinearLayout(this);
        presetRow.setOrientation(LinearLayout.HORIZONTAL);
        for (int i = 0; i < presetIds.length; i++) {
            final String pid = presetIds[i];
            Button b = makePillButton(presetLabels[i], "#1E293B");
            b.setOnClickListener(v -> sendPost("/preset", "{\"preset\":\"" + pid + "\"}"));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, dp(38), 1f);
            if (i > 0) lp.leftMargin = dp(6);
            presetRow.addView(b, lp);
            presetButtons.add(b);
        }
        root.addView(presetRow);

        // Action row
        LinearLayout actionRow = new LinearLayout(this);
        actionRow.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams arLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        arLp.topMargin = dp(8);
        arLp.bottomMargin = dp(12);

        Button tapBtn = makePillButton("Tap Impulse", "#1D4ED8");
        tapBtn.setOnClickListener(v ->
            sendPost("/impulse", "{\"type\":\"tap\",\"nx\":0.62,\"ny\":0.38,\"intensity\":1.3,\"durationMs\":65}"));
        actionRow.addView(tapBtn, new LinearLayout.LayoutParams(0, dp(38), 1f));

        stepModeBtn = makePillButton("Step: Pass", "#334155");
        stepModeBtn.setOnClickListener(v -> {
            String next = "passthrough".equals(currentStepMode) ? "override" : "passthrough";
            sendPost("/config", "{\"stepMode\":\"" + next + "\"}");
        });
        LinearLayout.LayoutParams smLp = new LinearLayout.LayoutParams(0, dp(38), 1f);
        smLp.leftMargin = dp(8);
        actionRow.addView(stepModeBtn, smLp);

        Button verifyBtn = makePillButton("E2E Check", "#059669");
        verifyBtn.setOnClickListener(v -> runE2eReport());
        LinearLayout.LayoutParams vbLp = new LinearLayout.LayoutParams(0, dp(38), 1f);
        vbLp.leftMargin = dp(8);
        actionRow.addView(verifyBtn, vbLp);
        root.addView(actionRow, arLp);

        // Waveform canvas
        waveformView = new WaveformView(this);
        LinearLayout.LayoutParams wfLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, dp(200));
        wfLp.bottomMargin = dp(12);
        root.addView(waveformView, wfLp);

        // Live multi-channel telemetry card
        telemetryView = makeCardText();
        LinearLayout.LayoutParams tLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        tLp.bottomMargin = dp(12);
        root.addView(telemetryView, tLp);

        // E2E verification card
        verifyView = makeCardText();
        verifyView.setText("E2E Self-Check: tap 'E2E Check' or switch to Browse/Walk to validate...");
        root.addView(verifyView);

        return scroll;
    }

    private TextView makeCardText() {
        TextView tv = new TextView(this);
        tv.setTextColor(Color.parseColor("#E2E8F0"));
        tv.setTextSize(11.5f);
        tv.setTypeface(Typeface.MONOSPACE);
        tv.setPadding(dp(14), dp(12), dp(14), dp(12));
        tv.setBackground(pillDrawable("#1E293B"));
        tv.setLineSpacing(4f, 1.0f);
        return tv;
    }

    private Button makePillButton(String text, String colorHex) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextColor(Color.WHITE);
        b.setTextSize(12f);
        b.setPadding(dp(6), 0, dp(6), 0);
        b.setBackground(pillDrawable(colorHex));
        return b;
    }

    private GradientDrawable pillDrawable(String colorHex) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(Color.parseColor(colorHex));
        d.setCornerRadius(dp(10));
        return d;
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }

    private void registerJavaSensors() {
        if (sensorManager == null) return;
        int[] types = new int[] {
            Sensor.TYPE_ACCELEROMETER,
            Sensor.TYPE_GYROSCOPE,
            Sensor.TYPE_GRAVITY,
            Sensor.TYPE_LINEAR_ACCELERATION,
            Sensor.TYPE_MAGNETIC_FIELD,
            Sensor.TYPE_ROTATION_VECTOR,
            Sensor.TYPE_LIGHT,
            Sensor.TYPE_ACCELEROMETER_UNCALIBRATED
        };
        for (int t : types) {
            Sensor s = sensorManager.getDefaultSensor(t);
            if (s != null) {
                sensorManager.registerListener(this, s, SensorManager.SENSOR_DELAY_GAME);
            }
        }
    }

    @Override
    public void onSensorChanged(SensorEvent event) {
        switch (event.sensor.getType()) {
            case Sensor.TYPE_ACCELEROMETER:
                System.arraycopy(event.values, 0, jAcc, 0, 3);
                jAccCount++;
                accNormHist[histIdx] = norm3(jAcc);
                gyroNormHist[histIdx] = norm3(jGyro);
                histIdx = (histIdx + 1) % accNormHist.length;
                if (histCount < accNormHist.length) histCount++;
                waveformView.pushSample(jLin[0], jLin[1], jLin[2], jGyro[0], jGyro[1], jGyro[2]);
                break;
            case Sensor.TYPE_GYROSCOPE:
                System.arraycopy(event.values, 0, jGyro, 0, 3);
                break;
            case Sensor.TYPE_GRAVITY:
                System.arraycopy(event.values, 0, jGrav, 0, 3);
                break;
            case Sensor.TYPE_LINEAR_ACCELERATION:
                System.arraycopy(event.values, 0, jLin, 0, 3);
                break;
            case Sensor.TYPE_MAGNETIC_FIELD:
                System.arraycopy(event.values, 0, jMag, 0, 3);
                break;
            case Sensor.TYPE_ROTATION_VECTOR:
                System.arraycopy(event.values, 0, jRot, 0, Math.min(4, event.values.length));
                break;
            case Sensor.TYPE_LIGHT:
                jLight = event.values[0];
                break;
            case Sensor.TYPE_PROXIMITY:
                jProx = event.values[0];
                break;
            case Sensor.TYPE_ACCELEROMETER_UNCALIBRATED:
                System.arraycopy(event.values, 0, jAccUncal, 0, Math.min(6, event.values.length));
                break;
            default:
                break;
        }
    }

    @Override
    public void onAccuracyChanged(Sensor sensor, int accuracy) {}

    private void pollServerStatus() {
        ioExec.execute(() -> {
            try {
                String raw = httpRequest("GET", BASE_URL + "/status", null);
                JSONObject obj = new JSONObject(raw);
                lastStatus = obj;
                currentPreset = obj.optString("preset", "passthrough");
                currentStepMode = obj.optString("stepMode", "passthrough");
                boolean active = obj.optBoolean("active", false);
                uiHandler.post(() -> {
                    badgeView.setText(active
                        ? ("ACTIVE · " + currentPreset.toUpperCase(Locale.US))
                        : "PASSTHROUGH · :17920");
                    badgeView.setBackground(pillDrawable(active ? "#059669" : "#475569"));
                    stepModeBtn.setText("override".equals(currentStepMode) ? "Step: Ovr" : "Step: Pass");
                    for (int i = 0; i < presetIds.length; i++) {
                        boolean sel = presetIds[i].equals(currentPreset);
                        presetButtons.get(i).setBackground(pillDrawable(sel ? "#2563EB" : "#1E293B"));
                    }
                });
            } catch (Throwable err) {
                lastStatus = null;
                uiHandler.post(() -> {
                    badgeView.setText("OFFLINE (Enable in LSPosed)");
                    badgeView.setBackground(pillDrawable("#B91C1C"));
                });
            }
        });
    }

    private void sendPost(String path, String jsonBody) {
        ioExec.execute(() -> {
            try {
                httpRequest("POST", BASE_URL + path, jsonBody);
                pollServerStatus();
            } catch (Throwable ignored) {
            }
        });
    }

    private void refreshTelemetry() {
        JSONObject ndk = readNativeSnapshot();
        float[] nAcc = extractNdkVec3(ndk, "1");
        float[] nGyro = extractNdkVec3(ndk, "4");

        StringBuilder sb = new StringBuilder();
        sb.append("[LIVE CHANNELS · Java vs Native NDK]\n");
        sb.append(String.format(Locale.US, "Java ACC : %+6.3f, %+6.3f, %+6.3f\n", jAcc[0], jAcc[1], jAcc[2]));
        sb.append(String.format(Locale.US, "NDK  ACC : %+6.3f, %+6.3f, %+6.3f\n", nAcc[0], nAcc[1], nAcc[2]));
        sb.append(String.format(Locale.US, "Java GYR : %+6.3f, %+6.3f, %+6.3f\n", jGyro[0], jGyro[1], jGyro[2]));
        sb.append(String.format(Locale.US, "NDK  GYR : %+6.3f, %+6.3f, %+6.3f\n", nGyro[0], nGyro[1], nGyro[2]));
        sb.append(String.format(Locale.US, "GRAVITY  : %+6.3f, %+6.3f, %+6.3f\n", jGrav[0], jGrav[1], jGrav[2]));
        sb.append(String.format(Locale.US, "LIN_ACC  : %+6.3f, %+6.3f, %+6.3f\n", jLin[0], jLin[1], jLin[2]));
        sb.append(String.format(Locale.US, "MAG (uT) : %+6.2f, %+6.2f, %+6.2f (|M|=%.1f)\n",
            jMag[0], jMag[1], jMag[2], norm3(jMag)));
        sb.append(String.format(Locale.US, "ROT_VEC  : %+.3f, %+.3f, %+.3f, %+.3f\n",
            jRot[0], jRot[1], jRot[2], jRot[3]));
        sb.append(String.format(Locale.US, "LIGHT/PRX: %.1f lux · %.1f cm", jLight, jProx >= 0 ? jProx : 5.0f));

        JSONObject st = lastStatus;
        if (st != null) {
            JSONObject hook = st.optJSONObject("hook");
            if (hook != null) {
                sb.append(String.format(Locale.US,
                    "\nHOOK     : sensors=%d rewritten=%d injected=%d dcHits=%d",
                    hook.optInt("registeredSensors", 0),
                    hook.optLong("eventsRewritten", 0),
                    hook.optLong("eventsInjected", 0),
                    hook.optLong("directChannelHits", 0)));
            }
        }
        telemetryView.setText(sb.toString());
        runE2eReport();
    }

    private void runE2eReport() {
        JSONObject st = lastStatus;
        JSONObject ndk = readNativeSnapshot();
        float[] nAcc = extractNdkVec3(ndk, "1");
        float[] nGyro = extractNdkVec3(ndk, "4");

        boolean hookOk = st != null && st.optJSONObject("hook") != null
            && st.optJSONObject("hook").optBoolean("sendEvents", false);
        boolean active = st != null && st.optBoolean("active", false);
        long rewritten = (st != null && st.optJSONObject("hook") != null)
            ? st.optJSONObject("hook").optLong("eventsRewritten", 0) : 0;

        float javaNdkDiff = dist3(jAcc, nAcc);
        float gyroDiff = dist3(jGyro, nGyro);
        float glErr = (float) Math.sqrt(
            sq(jAcc[0] - (jGrav[0] + jLin[0])) +
            sq(jAcc[1] - (jGrav[1] + jLin[1])) +
            sq(jAcc[2] - (jGrav[2] + jLin[2])));
        float uncalErr = (float) Math.sqrt(
            sq((jAccUncal[0] - jAccUncal[3]) - jAcc[0]) +
            sq((jAccUncal[1] - jAccUncal[4]) - jAcc[1]) +
            sq((jAccUncal[2] - jAccUncal[5]) - jAcc[2]));
        float magNorm = norm3(jMag);
        float accStd = stddev(accNormHist, histCount);
        float gyroStd = stddev(gyroNormHist, histCount);

        boolean c1 = hookOk && (!active || rewritten > 0);
        boolean c2 = NativeVerifier.isLoaded() && javaNdkDiff < 0.35f && gyroDiff < 0.15f;
        boolean c3 = glErr < 0.35f;
        boolean c4 = uncalErr < 0.35f;
        boolean c5 = magNorm > 20f && magNorm < 80f;
        boolean c6 = !active || (accStd > 0.002f || gyroStd > 0.0005f);

        StringBuilder sb = new StringBuilder();
        sb.append("[E2E PHYSICAL COHERENCE VERIFICATION]\n");
        sb.append(mark(c1)).append(" Hook & Rewrite (rewritten=").append(rewritten).append(")\n");
        sb.append(mark(c2)).append(String.format(Locale.US, " Java == NDK ASensor (dAcc=%.3f dGyr=%.3f)\n", javaNdkDiff, gyroDiff));
        sb.append(mark(c3)).append(String.format(Locale.US, " Acc == Gravity + LinearAcc (err=%.3f)\n", glErr));
        sb.append(mark(c4)).append(String.format(Locale.US, " Uncal - Bias == Cal (err=%.3f)\n", uncalErr));
        sb.append(mark(c5)).append(String.format(Locale.US, " Geomagnetic Field Norm (%.1f uT)\n", magNorm));
        sb.append(mark(c6)).append(String.format(Locale.US, " Non-Stationary Motion (stdA=%.4f stdG=%.4f)", accStd, gyroStd));
        verifyView.setText(sb.toString());
    }

    private static String mark(boolean pass) {
        return pass ? "[PASS]" : "[WARN]";
    }

    private static JSONObject readNativeSnapshot() {
        if (!NativeVerifier.isLoaded()) return null;
        try {
            return new JSONObject(NativeVerifier.nativeSnapshotJson());
        } catch (Throwable ignored) {
            return null;
        }
    }

    private static float[] extractNdkVec3(JSONObject ndk, String key) {
        float[] out = new float[3];
        if (ndk == null) return out;
        JSONObject s = ndk.optJSONObject(key);
        if (s == null) return out;
        JSONArray v = s.optJSONArray("v");
        if (v == null) return out;
        for (int i = 0; i < 3 && i < v.length(); i++) {
            out[i] = (float) v.optDouble(i, 0.0);
        }
        return out;
    }

    private static float sq(float x) { return x * x; }

    private static float norm3(float[] v) {
        return (float) Math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    }

    private static float dist3(float[] a, float[] b) {
        return (float) Math.sqrt(sq(a[0] - b[0]) + sq(a[1] - b[1]) + sq(a[2] - b[2]));
    }

    private static float stddev(float[] arr, int n) {
        if (n < 4) return 0f;
        float sum = 0f;
        for (int i = 0; i < n; i++) sum += arr[i];
        float mean = sum / n;
        float var = 0f;
        for (int i = 0; i < n; i++) var += sq(arr[i] - mean);
        return (float) Math.sqrt(var / n);
    }

    private static String httpRequest(String method, String urlStr, String body) throws Exception {
        HttpURLConnection conn = (HttpURLConnection) new URL(urlStr).openConnection();
        conn.setConnectTimeout(800);
        conn.setReadTimeout(800);
        conn.setRequestMethod(method);
        if (body != null) {
            conn.setDoOutput(true);
            conn.setRequestProperty("Content-Type", "application/json");
            byte[] bytes = body.getBytes(StandardCharsets.UTF_8);
            try (OutputStream os = conn.getOutputStream()) {
                os.write(bytes);
            }
        }
        StringBuilder sb = new StringBuilder();
        try (BufferedReader br = new BufferedReader(
            new InputStreamReader(conn.getInputStream(), StandardCharsets.UTF_8))) {
            String line;
            while ((line = br.readLine()) != null) sb.append(line);
        } finally {
            conn.disconnect();
        }
        return sb.toString();
    }
}
