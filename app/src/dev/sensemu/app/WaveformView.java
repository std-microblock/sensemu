package dev.sensemu.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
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

    private final float density;
    private final Paint bgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint dividerPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint zeroLinePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint labelPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint linePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();

    private final int[] motionColors = new int[3];
    private final int[] rotationColors = new int[3];

    public WaveformView(Context context, MaterialYouPalette p) {
        super(context);
        this.density = context.getResources().getDisplayMetrics().density;

        bgPaint.setColor(p.surfaceContainerLow);
        dividerPaint.setColor(MaterialYouPalette.withAlpha(p.outlineVariant, 0.55f));
        dividerPaint.setStrokeWidth(dp(1f));
        zeroLinePaint.setColor(MaterialYouPalette.withAlpha(p.outlineVariant, 0.28f));
        zeroLinePaint.setStrokeWidth(dp(1f));

        labelPaint.setColor(MaterialYouPalette.withAlpha(p.onSurfaceVariant, 0.85f));
        labelPaint.setTextSize(sp(11.5f));
        labelPaint.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));

        linePaint.setStyle(Paint.Style.STROKE);
        linePaint.setStrokeWidth(dp(2.2f));
        linePaint.setStrokeCap(Paint.Cap.ROUND);
        linePaint.setStrokeJoin(Paint.Join.ROUND);

        // Harmonious Material You tonal series colors
        motionColors[0] = p.primary;
        motionColors[1] = p.success;
        motionColors[2] = p.tertiary;

        rotationColors[0] = p.tertiary;
        rotationColors[1] = p.primary;
        rotationColors[2] = MaterialYouPalette.withAlpha(p.onSurfaceVariant, 0.7f);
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
        float radius = dp(20f);
        float padX = dp(14f);

        canvas.drawRoundRect(0, 0, w, h, radius, radius, bgPaint);

        float mid = h * 0.5f;
        canvas.drawLine(padX, mid, w - padX, mid, dividerPaint);

        float topPlotStart = dp(28f);
        float topPlotEnd = mid - dp(10f);
        float botPlotStart = mid + dp(28f);
        float botPlotEnd = h - dp(10f);

        canvas.drawLine(padX, (topPlotStart + topPlotEnd) * 0.5f, w - padX, (topPlotStart + topPlotEnd) * 0.5f, zeroLinePaint);
        canvas.drawLine(padX, (botPlotStart + botPlotEnd) * 0.5f, w - padX, (botPlotStart + botPlotEnd) * 0.5f, zeroLinePaint);

        canvas.drawText("Motion", padX, dp(19f), labelPaint);
        canvas.drawText("Rotation", padX, mid + dp(19f), labelPaint);

        if (count < 2) return;

        drawSeries(canvas, ax, topPlotStart, topPlotEnd, 3.2f, motionColors[0], padX);
        drawSeries(canvas, ay, topPlotStart, topPlotEnd, 3.2f, motionColors[1], padX);
        drawSeries(canvas, az, topPlotStart, topPlotEnd, 3.2f, motionColors[2], padX);

        drawSeries(canvas, gx, botPlotStart, botPlotEnd, 0.65f, rotationColors[0], padX);
        drawSeries(canvas, gy, botPlotStart, botPlotEnd, 0.65f, rotationColors[1], padX);
        drawSeries(canvas, gz, botPlotStart, botPlotEnd, 0.65f, rotationColors[2], padX);
    }

    private void drawSeries(Canvas canvas, float[] buf, float top, float bottom, float range, int color, float padX) {
        float w = getWidth() - padX * 2f;
        float center = (top + bottom) * 0.5f;
        float halfH = (bottom - top) * 0.44f;
        int start = (head - count + CAPACITY) % CAPACITY;

        path.reset();
        for (int i = 0; i < count; i++) {
            float val = buf[(start + i) % CAPACITY];
            float clamped = Math.max(-range, Math.min(range, val));
            float px = padX + (w * i) / (CAPACITY - 1);
            float py = center - (clamped / range) * halfH;
            if (i == 0) path.moveTo(px, py);
            else path.lineTo(px, py);
        }
        linePaint.setColor(color);
        canvas.drawPath(path, linePaint);
    }

    private float dp(float v) {
        return v * density;
    }

    private float sp(float v) {
        return v * getResources().getDisplayMetrics().scaledDensity;
    }
}
