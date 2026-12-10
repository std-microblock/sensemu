package dev.sensemu.app;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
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

    private MaterialYouPalette palette;
    private SensorManager sensorManager;
    private WaveformView waveformView;

    // Header status pill
    private LinearLayout statusPill;
    private View statusDot;
    private TextView statusLabel;

    // Mode selector chips
    private final List<TextView> presetChips = new ArrayList<>();
    private final String[] presetIds = new String[] {
        "passthrough", "handheld_browse", "handheld_walk", "desk_touch", "shake"
    };
    private final String[] presetLabels = new String[] {
        "Off", "Browse", "Walk", "Desk", "Shake"
    };

    // Metric cards (2x2)
    private TextView accPrimary, accSub;
    private TextView gyroPrimary, gyroSub;
    private TextView compassPrimary, compassSub;
    private TextView ambientPrimary, ambientSub;

    // Status checks (2x3)
    private TextView healthSummaryBadge;
    private final View[] checkDots = new View[6];
    private final TextView[] checkLabels = new TextView[6];
    private static final String[] CHECK_TITLES = new String[] {
        "Service", "Sync", "Gravity", "Calibration", "Magnetic", "Motion"
    };

    // Latest Java SensorManager readings
    private final float[] jAcc = new float[3];
    private final float[] jGyro = new float[3];
    private final float[] jGrav = new float[3];
    private final float[] jLin = new float[3];
    private final float[] jMag = new float[3];
    private final float[] jRot = new float[4];
    private final float[] jAccUncal = new float[6];
    private final float[] rotMat = new float[9];
    private final float[] orientRad = new float[3];
    private float jLight = 0f;

    // Rolling window for natural motion check
    private final float[] accNormHist = new float[64];
    private final float[] gyroNormHist = new float[64];
    private int histIdx = 0;
    private int histCount = 0;

    private volatile JSONObject lastStatus = null;
    private volatile String currentPreset = "passthrough";

    private final Runnable pollTask = new Runnable() {
        @Override
        public void run() {
            pollServerStatus();
            refreshMetricsAndChecks();
            uiHandler.postDelayed(this, 300);
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        palette = MaterialYouPalette.of(this);
        sensorManager = (SensorManager) getSystemService(SENSOR_SERVICE);
        setContentView(buildUi());
        setupEdgeToEdge();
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

    private void setupEdgeToEdge() {
        Window w = getWindow();
        w.setStatusBarColor(Color.TRANSPARENT);
        w.setNavigationBarColor(Color.TRANSPARENT);
        if (Build.VERSION.SDK_INT >= 30) {
            w.setDecorFitsSystemWindows(false);
            WindowInsetsController ctrl = w.getInsetsController();
            if (ctrl != null) {
                int lightFlag = palette.dark ? 0
                    : (WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                        | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS);
                ctrl.setSystemBarsAppearance(
                    lightFlag,
                    WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                        | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS);
            }
        }
    }

    private View buildUi() {
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(palette.surface);
        scroll.setOverScrollMode(View.OVER_SCROLL_ALWAYS);
        scroll.setVerticalScrollBarEnabled(false);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        final int hPad = dp(20);
        root.setPadding(hPad, dp(24), hPad, dp(28));

        if (Build.VERSION.SDK_INT >= 30) {
            root.setOnApplyWindowInsetsListener((v, insets) -> {
                android.graphics.Insets sys = insets.getInsets(WindowInsets.Type.systemBars());
                v.setPadding(hPad, sys.top + dp(16), hPad, sys.bottom + dp(24));
                return insets;
            });
        }

        scroll.addView(root, new ViewGroup.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        // 1. Top App Bar (Minimal Material You)
        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams hLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        hLp.bottomMargin = dp(14);

        TextView title = new TextView(this);
        title.setText("sensemu");
        title.setTextColor(palette.onSurface);
        title.setTextSize(28f);
        title.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        title.setLetterSpacing(-0.02f);
        header.addView(title, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        statusPill = new LinearLayout(this);
        statusPill.setOrientation(LinearLayout.HORIZONTAL);
        statusPill.setGravity(Gravity.CENTER_VERTICAL);
        statusPill.setPadding(dp(12), dp(7), dp(14), dp(7));
        statusPill.setBackground(roundRect(palette.surfaceContainerHigh, 999f));

        statusDot = new View(this);
        statusDot.setBackground(circle(palette.onSurfaceVariant));
        LinearLayout.LayoutParams dotLp = new LinearLayout.LayoutParams(dp(8), dp(8));
        dotLp.rightMargin = dp(7);
        statusPill.addView(statusDot, dotLp);

        statusLabel = new TextView(this);
        statusLabel.setText("Off");
        statusLabel.setTextColor(palette.onSurfaceVariant);
        statusLabel.setTextSize(13f);
        statusLabel.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        statusPill.addView(statusLabel);

        header.addView(statusPill);
        root.addView(header, hLp);

        // 2. Mode & Quick Action Card
        LinearLayout modeCard = makeCard(28f);
        modeCard.addView(makeSectionLabel("Mode"));

        LinearLayout chipRow = new LinearLayout(this);
        chipRow.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams crLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        crLp.topMargin = dp(10);
        for (int i = 0; i < presetIds.length; i++) {
            final String pid = presetIds[i];
            TextView chip = makeChip(presetLabels[i]);
            chip.setOnClickListener(v -> sendPost("/preset", "{\"preset\":\"" + pid + "\"}"));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, dp(42), 1f);
            if (i > 0) lp.leftMargin = dp(6);
            chipRow.addView(chip, lp);
            presetChips.add(chip);
        }
        modeCard.addView(chipRow, crLp);

        LinearLayout actionRow = new LinearLayout(this);
        actionRow.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams arLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        arLp.topMargin = dp(10);

        TextView tapBtn = makeTonalButton("Simulate Tap");
        tapBtn.setOnClickListener(v ->
            sendPost("/impulse", "{\"type\":\"tap\",\"nx\":0.62,\"ny\":0.38,\"intensity\":1.3,\"durationMs\":65}"));
        actionRow.addView(tapBtn, new LinearLayout.LayoutParams(0, dp(42), 1f));

        TextView verifyBtn = makeTonalButton("Verify");
        verifyBtn.setOnClickListener(v -> {
            pollServerStatus();
            refreshMetricsAndChecks();
        });
        LinearLayout.LayoutParams vbLp = new LinearLayout.LayoutParams(0, dp(42), 1f);
        vbLp.leftMargin = dp(10);
        actionRow.addView(verifyBtn, vbLp);
        modeCard.addView(actionRow, arLp);

        root.addView(modeCard, cardLayoutParams(10));

        // 3. Live Motion Waveform Card
        LinearLayout waveCard = makeCard(28f);
        waveCard.setPadding(dp(12), dp(12), dp(12), dp(12));
        waveformView = new WaveformView(this, palette);
        waveCard.addView(waveformView, new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, dp(162)));
        root.addView(waveCard, cardLayoutParams(10));

        // 4. Live Readings 2x2 Grid
        LinearLayout gridRow1 = new LinearLayout(this);
        gridRow1.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout accCard = makeMetricCard("Acceleration", out -> { accPrimary = out[0]; accSub = out[1]; });
        LinearLayout gyroCard = makeMetricCard("Gyroscope", out -> { gyroPrimary = out[0]; gyroSub = out[1]; });
        gridRow1.addView(accCard, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        LinearLayout.LayoutParams rightLp1 = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        rightLp1.leftMargin = dp(10);
        gridRow1.addView(gyroCard, rightLp1);
        root.addView(gridRow1, cardLayoutParams(10));

        LinearLayout gridRow2 = new LinearLayout(this);
        gridRow2.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout compCard = makeMetricCard("Compass", out -> { compassPrimary = out[0]; compassSub = out[1]; });
        LinearLayout ambCard = makeMetricCard("Ambient", out -> { ambientPrimary = out[0]; ambientSub = out[1]; });
        gridRow2.addView(compCard, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        LinearLayout.LayoutParams rightLp2 = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        rightLp2.leftMargin = dp(10);
        gridRow2.addView(ambCard, rightLp2);
        root.addView(gridRow2, cardLayoutParams(10));

        // 5. Status & Consistency Card (clean 2x3 indicator grid)
        LinearLayout statusCard = makeCard(28f);
        LinearLayout statusHeader = new LinearLayout(this);
        statusHeader.setOrientation(LinearLayout.HORIZONTAL);
        statusHeader.setGravity(Gravity.CENTER_VERTICAL);
        TextView stTitle = makeSectionLabel("Status");
        statusHeader.addView(stTitle, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        healthSummaryBadge = new TextView(this);
        healthSummaryBadge.setText("Checking");
        healthSummaryBadge.setTextColor(palette.onSurfaceVariant);
        healthSummaryBadge.setTextSize(12f);
        healthSummaryBadge.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        healthSummaryBadge.setPadding(dp(10), dp(4), dp(10), dp(4));
        healthSummaryBadge.setBackground(roundRect(palette.surfaceContainerHigh, 999f));
        statusHeader.addView(healthSummaryBadge);
        statusCard.addView(statusHeader);

        for (int r = 0; r < 3; r++) {
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            LinearLayout.LayoutParams rLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            rLp.topMargin = dp(r == 0 ? 12 : 8);
            for (int c = 0; c < 2; c++) {
                int idx = r * 2 + c;
                LinearLayout item = makeCheckItem(idx, CHECK_TITLES[idx]);
                LinearLayout.LayoutParams iLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
                if (c == 1) iLp.leftMargin = dp(8);
                row.addView(item, iLp);
            }
            statusCard.addView(row, rLp);
        }
        root.addView(statusCard, cardLayoutParams(8));

        updatePresetChipStyles("passthrough");
        return scroll;
    }

    private interface MetricHolder {
        void accept(TextView[] views);
    }

    private LinearLayout makeMetricCard(String title, MetricHolder holder) {
        LinearLayout card = makeCard(24f);
        card.setPadding(dp(15), dp(12), dp(15), dp(12));

        TextView label = makeSectionLabel(title);
        card.addView(label);

        TextView primary = new TextView(this);
        primary.setText("--");
        primary.setTextColor(palette.onSurface);
        primary.setTextSize(19f);
        primary.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        primary.setFontFeatureSettings("tnum");
        LinearLayout.LayoutParams pLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        pLp.topMargin = dp(4);
        card.addView(primary, pLp);

        TextView sub = new TextView(this);
        sub.setText("--");
        sub.setTextColor(palette.onSurfaceVariant);
        sub.setTextSize(12f);
        sub.setFontFeatureSettings("tnum");
        sub.setSingleLine(true);
        LinearLayout.LayoutParams sLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        sLp.topMargin = dp(2);
        card.addView(sub, sLp);

        holder.accept(new TextView[] { primary, sub });
        return card;
    }

    private LinearLayout makeCheckItem(int idx, String title) {
        LinearLayout item = new LinearLayout(this);
        item.setOrientation(LinearLayout.HORIZONTAL);
        item.setGravity(Gravity.CENTER_VERTICAL);
        item.setPadding(dp(12), dp(8), dp(12), dp(8));
        item.setBackground(roundRect(palette.surfaceContainerLow, 14f));

        View dot = new View(this);
        dot.setBackground(circle(palette.outlineVariant));
        LinearLayout.LayoutParams dLp = new LinearLayout.LayoutParams(dp(8), dp(8));
        dLp.rightMargin = dp(8);
        item.addView(dot, dLp);

        TextView tv = new TextView(this);
        tv.setText(title);
        tv.setTextColor(palette.onSurface);
        tv.setTextSize(12.5f);
        tv.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        item.addView(tv);

        checkDots[idx] = dot;
        checkLabels[idx] = tv;
        return item;
    }

    private LinearLayout makeCard(float cornerDp) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(16), dp(14), dp(16), dp(14));
        card.setBackground(roundRect(palette.surfaceContainer, cornerDp));
        return card;
    }

    private LinearLayout.LayoutParams cardLayoutParams(int bottomDp) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = dp(bottomDp);
        return lp;
    }

    private TextView makeSectionLabel(String text) {
        TextView tv = new TextView(this);
        tv.setText(text);
        tv.setTextColor(palette.onSurfaceVariant);
        tv.setTextSize(12.5f);
        tv.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        return tv;
    }

    private TextView makeChip(String text) {
        TextView tv = new TextView(this);
        tv.setText(text);
        tv.setGravity(Gravity.CENTER);
        tv.setTextSize(13f);
        tv.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        tv.setClickable(true);
        tv.setFocusable(true);
        return tv;
    }

    private TextView makeTonalButton(String text) {
        TextView tv = new TextView(this);
        tv.setText(text);
        tv.setGravity(Gravity.CENTER);
        tv.setTextColor(palette.onSecondaryContainer);
        tv.setTextSize(13.5f);
        tv.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        tv.setBackground(rippleRoundRect(palette.secondaryContainer, palette.primary, 999f));
        tv.setClickable(true);
        tv.setFocusable(true);
        return tv;
    }

    private void updatePresetChipStyles(String activePreset) {
        for (int i = 0; i < presetIds.length; i++) {
            boolean selected = presetIds[i].equals(activePreset);
            TextView chip = presetChips.get(i);
            chip.setTextColor(selected ? palette.onPrimary : palette.onSurfaceVariant);
            chip.setBackground(rippleRoundRect(
                selected ? palette.primary : palette.surfaceContainerHigh,
                selected ? palette.onPrimary : palette.primary,
                999f));
        }
    }

    private Drawable roundRect(int color, float radiusDp) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(dp(radiusDp));
        return d;
    }

    private Drawable rippleRoundRect(int fillColor, int rippleBase, float radiusDp) {
        Drawable content = roundRect(fillColor, radiusDp);
        int rippleColor = MaterialYouPalette.withAlpha(rippleBase, 0.16f);
        return new RippleDrawable(ColorStateList.valueOf(rippleColor), content, null);
    }

    private Drawable circle(int color) {
        GradientDrawable d = new GradientDrawable();
        d.setShape(GradientDrawable.OVAL);
        d.setColor(color);
        return d;
    }

    private int dp(float v) {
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
                boolean active = obj.optBoolean("active", false);
                uiHandler.post(() -> {
                    if (active) {
                        statusPill.setBackground(roundRect(palette.primaryContainer, 999f));
                        statusDot.setBackground(circle(palette.primary));
                        statusLabel.setTextColor(palette.onPrimaryContainer);
                        statusLabel.setText("Active");
                    } else {
                        statusPill.setBackground(roundRect(palette.surfaceContainerHigh, 999f));
                        statusDot.setBackground(circle(palette.onSurfaceVariant));
                        statusLabel.setTextColor(palette.onSurfaceVariant);
                        statusLabel.setText("Off");
                    }
                    updatePresetChipStyles(currentPreset);
                });
            } catch (Throwable err) {
                lastStatus = null;
                uiHandler.post(() -> {
                    statusPill.setBackground(roundRect(palette.errorContainer, 999f));
                    statusDot.setBackground(circle(palette.onErrorContainer));
                    statusLabel.setTextColor(palette.onErrorContainer);
                    statusLabel.setText("Offline");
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

    private void refreshMetricsAndChecks() {
        // 1. Update 2x2 metric cards (clean, human-friendly values)
        float accMag = norm3(jAcc);
        accPrimary.setText(String.format(Locale.US, "%.1f m/s²", accMag));
        accSub.setText(String.format(Locale.US, "%+.1f · %+.1f · %+.1f", jAcc[0], jAcc[1], jAcc[2]));

        float gyroMag = norm3(jGyro);
        gyroPrimary.setText(String.format(Locale.US, "%.2f rad/s", gyroMag));
        gyroSub.setText(String.format(Locale.US, "%+.2f · %+.2f · %+.2f", jGyro[0], jGyro[1], jGyro[2]));

        float azimuthDeg = computeAzimuthDeg();
        float magNorm = norm3(jMag);
        compassPrimary.setText(String.format(Locale.US, "%.0f° %s", azimuthDeg, cardinalDir(azimuthDeg)));
        compassSub.setText(String.format(Locale.US, "%.1f µT", magNorm));

        float tiltDeg = computeTiltDeg();
        ambientPrimary.setText(String.format(Locale.US, "%.0f lux", jLight));
        ambientSub.setText(String.format(Locale.US, "%.0f° tilt", tiltDeg));

        // 2. Run all 6 E2E physical coherence checks silently under the hood
        JSONObject st = lastStatus;
        JSONObject ndk = readNativeSnapshot();
        float[] nAcc = extractNdkVec3(ndk, "1");
        float[] nGyro = extractNdkVec3(ndk, "4");

        boolean serviceOk = st != null && st.optJSONObject("hook") != null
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
        float accStd = stddev(accNormHist, histCount);
        float gyroStd = stddev(gyroNormHist, histCount);

        boolean[] results = new boolean[] {
            serviceOk && (!active || rewritten > 0),
            NativeVerifier.isLoaded() && accMag > 1.0f && javaNdkDiff < 0.35f && gyroDiff < 0.15f,
            accMag > 1.0f && glErr < 0.35f,
            accMag > 1.0f && uncalErr < 0.35f,
            magNorm > 20f && magNorm < 80f,
            !active || (accStd > 0.002f || gyroStd > 0.0005f)
        };

        int passed = 0;
        for (int i = 0; i < results.length; i++) {
            boolean ok = results[i];
            if (ok) passed++;
            checkDots[i].setBackground(circle(ok ? palette.success : palette.warning));
            checkLabels[i].setTextColor(ok ? palette.onSurface : palette.onSurfaceVariant);
        }

        if (passed == results.length) {
            healthSummaryBadge.setText("All Good");
            healthSummaryBadge.setBackground(roundRect(palette.successContainer, 999f));
            healthSummaryBadge.setTextColor(palette.onSuccessContainer);
        } else {
            healthSummaryBadge.setText(passed + " / " + results.length);
            healthSummaryBadge.setBackground(roundRect(palette.surfaceContainerHigh, 999f));
            healthSummaryBadge.setTextColor(palette.onSurfaceVariant);
        }
    }

    private float computeAzimuthDeg() {
        float rotNorm = jRot[0] * jRot[0] + jRot[1] * jRot[1] + jRot[2] * jRot[2] + jRot[3] * jRot[3];
        if (rotNorm > 0.01f) {
            SensorManager.getRotationMatrixFromVector(rotMat, jRot);
            SensorManager.getOrientation(rotMat, orientRad);
            float deg = (float) Math.toDegrees(orientRad[0]);
            if (deg < 0f) deg += 360f;
            return deg;
        }
        return 0f;
    }

    private float computeTiltDeg() {
        float gNorm = norm3(jGrav);
        if (gNorm < 1f) return 0f;
        float cosTilt = Math.max(-1f, Math.min(1f, jGrav[2] / gNorm));
        return (float) Math.toDegrees(Math.acos(cosTilt));
    }

    private static String cardinalDir(float deg) {
        String[] dirs = new String[] { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
        int idx = Math.round(((deg % 360f) + 360f) % 360f / 45f) % 8;
        return dirs[idx];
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
        double sum = 0;
        for (int i = 0; i < n; i++) sum += arr[i];
        double mean = sum / n;
        double acc = 0;
        for (int i = 0; i < n; i++) {
            double d = arr[i] - mean;
            acc += d * d;
        }
        return (float) Math.sqrt(acc / n);
    }

    private static String httpRequest(String method, String urlStr, String body) throws Exception {
        HttpURLConnection conn = (HttpURLConnection) new URL(urlStr).openConnection();
        conn.setConnectTimeout(800);
        conn.setReadTimeout(1200);
        conn.setRequestMethod(method);
        if (body != null) {
            conn.setDoOutput(true);
            conn.setRequestProperty("Content-Type", "application/json");
            byte[] bytes = body.getBytes(StandardCharsets.UTF_8);
            try (OutputStream os = conn.getOutputStream()) {
                os.write(bytes);
            }
        }
        int code = conn.getResponseCode();
        BufferedReader br = new BufferedReader(new InputStreamReader(
            code >= 400 ? conn.getErrorStream() : conn.getInputStream(), StandardCharsets.UTF_8));
        StringBuilder sb = new StringBuilder();
        String line;
        while ((line = br.readLine()) != null) sb.append(line);
        br.close();
        conn.disconnect();
        return sb.toString();
    }
}
