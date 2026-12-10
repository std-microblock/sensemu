package dev.sensemu.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.view.View;

public final class WaveformView extends View {
    private static final int CAPACITY = 140;

    private final float[] ax = new float[CAPACITY];
    private final float[] ay = new float[CAPACITY];
    private final float[] az = new float[CAPACITY];
    private final float[] gx = new float[CAPACITY];
    private final float[] gy = new float[CAPACITY];
    private final float[] gz = new float[CAPACITY];
    private int head = 0;
    private int count = 0;

    private final Paint bgPaint = new Paint();
    private final Paint gridPaint = new Paint();
    private final Paint labelPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint linePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();

    private final int[] accColors = new int[] {
        Color.parseColor("#6E9BFF"),
        Color.parseColor("#3DDC84"),
        Color.parseColor("#F59E0B")
    };
    private final int[] gyroColors = new int[] {
        Color.parseColor("#A78BFA"),
        Color.parseColor("#38BDF8"),
        Color.parseColor("#FB7185")
    };

    public WaveformView(Context context) {
        super(context);
        bgPaint.setColor(Color.parseColor("#0B1120"));
        gridPaint.setColor(Color.parseColor("#1E293B"));
        gridPaint.setStrokeWidth(1.5f);
        labelPaint.setColor(Color.parseColor("#94A3B8"));
        labelPaint.setTextSize(28f);
        linePaint.setStyle(Paint.Style.STROKE);
        linePaint.setStrokeWidth(3.2f);
        linePaint.setStrokeCap(Paint.Cap.ROUND);
        linePaint.setStrokeJoin(Paint.Join.ROUND);
    }

    public void pushSample(float x, float y, float z, float wx, float wy, float wz) {
        ax[head] = x;
        ay[head] = y;
        az[head] = z;
        gx[head] = wx;
        gy[head] = wy;
        gz[head] = wz;
        head = (head + 1) % CAPACITY;
        if (count < CAPACITY) count++;
        postInvalidateOnAnimation();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float w = getWidth();
        float h = getHeight();
        canvas.drawRoundRect(0, 0, w, h, 24f, 24f, bgPaint);

        float mid = h * 0.5f;
        // Grid lines
        for (int i = 1; i <= 3; i++) {
            float y = h * i / 4f;
            canvas.drawLine(16f, y, w - 16f, y, gridPaint);
        }
        canvas.drawText("LINEAR_ACC (m/s^2)  X/Y/Z", 24f, 34f, labelPaint);
        canvas.drawText("GYRO (rad/s)        X/Y/Z", 24f, mid + 34f, labelPaint);

        if (count < 2) return;

        // Top half: Linear Acceleration [-3.5, +3.5] (shows fine hand tremor, tap shocks & gait)
        drawSeries(canvas, ax, 44f, mid - 12f, 3.5f, accColors[0]);
        drawSeries(canvas, ay, 44f, mid - 12f, 3.5f, accColors[1]);
        drawSeries(canvas, az, 44f, mid - 12f, 3.5f, accColors[2]);

        // Bottom half: Gyroscope [-0.65, +0.65]
        drawSeries(canvas, gx, mid + 44f, h - 14f, 0.65f, gyroColors[0]);
        drawSeries(canvas, gy, mid + 44f, h - 14f, 0.65f, gyroColors[1]);
        drawSeries(canvas, gz, mid + 44f, h - 14f, 0.65f, gyroColors[2]);
    }

    private void drawSeries(Canvas canvas, float[] buf, float top, float bottom, float range, int color) {
        float w = getWidth() - 32f;
        float center = (top + bottom) * 0.5f;
        float halfH = (bottom - top) * 0.45f;
        int start = (head - count + CAPACITY) % CAPACITY;

        path.reset();
        for (int i = 0; i < count; i++) {
            float val = buf[(start + i) % CAPACITY];
            float clamped = Math.max(-range, Math.min(range, val));
            float px = 16f + (w * i) / (CAPACITY - 1);
            float py = center - (clamped / range) * halfH;
            if (i == 0) path.moveTo(px, py);
            else path.lineTo(px, py);
        }
        linePaint.setColor(color);
        canvas.drawPath(path, linePaint);
    }
}
