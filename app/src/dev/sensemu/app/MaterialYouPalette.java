package dev.sensemu.app;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Color;
import android.os.Build;

/**
 * Pure Material You (Material 3) dynamic color palette backed by Android 12+
 * system wallpaper tonal resources (android.R.color.system_*), with graceful
 * Material 3 baseline fallbacks on Android 11.
 */
public final class MaterialYouPalette {
    public final boolean dark;
    public final int surface;
    public final int surfaceContainerLow;
    public final int surfaceContainer;
    public final int surfaceContainerHigh;
    public final int primary;
    public final int onPrimary;
    public final int primaryContainer;
    public final int onPrimaryContainer;
    public final int secondaryContainer;
    public final int onSecondaryContainer;
    public final int tertiary;
    public final int onSurface;
    public final int onSurfaceVariant;
    public final int outlineVariant;
    public final int success;
    public final int successContainer;
    public final int onSuccessContainer;
    public final int warning;
    public final int errorContainer;
    public final int onErrorContainer;

    private MaterialYouPalette(Context ctx) {
        int nightMask = ctx.getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK;
        this.dark = (nightMask == Configuration.UI_MODE_NIGHT_YES);

        if (Build.VERSION.SDK_INT >= 31) {
            if (dark) {
                int n900 = ctx.getColor(android.R.color.system_neutral1_900);
                int n800 = ctx.getColor(android.R.color.system_neutral1_800);
                int n2_800 = ctx.getColor(android.R.color.system_neutral2_800);
                this.surface = blend(n900, Color.BLACK, 0.35f);
                this.surfaceContainerLow = blend(n900, n800, 0.25f);
                this.surfaceContainer = blend(n900, n800, 0.52f);
                this.surfaceContainerHigh = blend(n800, n2_800, 0.55f);
                this.primary = ctx.getColor(android.R.color.system_accent1_200);
                this.onPrimary = ctx.getColor(android.R.color.system_accent1_800);
                this.primaryContainer = ctx.getColor(android.R.color.system_accent1_700);
                this.onPrimaryContainer = ctx.getColor(android.R.color.system_accent1_100);
                this.secondaryContainer = ctx.getColor(android.R.color.system_accent2_700);
                this.onSecondaryContainer = ctx.getColor(android.R.color.system_accent2_100);
                this.tertiary = ctx.getColor(android.R.color.system_accent3_200);
                this.onSurface = ctx.getColor(android.R.color.system_neutral1_100);
                this.onSurfaceVariant = ctx.getColor(android.R.color.system_neutral2_200);
                this.outlineVariant = ctx.getColor(android.R.color.system_neutral2_700);
            } else {
                this.surface = ctx.getColor(android.R.color.system_neutral1_10);
                this.surfaceContainerLow = ctx.getColor(android.R.color.system_neutral1_50);
                this.surfaceContainer = blend(
                    ctx.getColor(android.R.color.system_neutral1_50),
                    ctx.getColor(android.R.color.system_neutral2_100),
                    0.45f);
                this.surfaceContainerHigh = ctx.getColor(android.R.color.system_neutral2_100);
                this.primary = ctx.getColor(android.R.color.system_accent1_600);
                this.onPrimary = Color.WHITE;
                this.primaryContainer = ctx.getColor(android.R.color.system_accent1_100);
                this.onPrimaryContainer = ctx.getColor(android.R.color.system_accent1_900);
                this.secondaryContainer = ctx.getColor(android.R.color.system_accent2_100);
                this.onSecondaryContainer = ctx.getColor(android.R.color.system_accent2_900);
                this.tertiary = ctx.getColor(android.R.color.system_accent3_600);
                this.onSurface = ctx.getColor(android.R.color.system_neutral1_900);
                this.onSurfaceVariant = ctx.getColor(android.R.color.system_neutral2_700);
                this.outlineVariant = ctx.getColor(android.R.color.system_neutral2_200);
            }
        } else {
            if (dark) {
                this.surface = Color.parseColor("#111318");
                this.surfaceContainerLow = Color.parseColor("#191C20");
                this.surfaceContainer = Color.parseColor("#1D2024");
                this.surfaceContainerHigh = Color.parseColor("#282A2F");
                this.primary = Color.parseColor("#AAC7FF");
                this.onPrimary = Color.parseColor("#0A305F");
                this.primaryContainer = Color.parseColor("#284777");
                this.onPrimaryContainer = Color.parseColor("#D6E3FF");
                this.secondaryContainer = Color.parseColor("#3E4759");
                this.onSecondaryContainer = Color.parseColor("#DAE2F9");
                this.tertiary = Color.parseColor("#DDBCE0");
                this.onSurface = Color.parseColor("#E2E2E9");
                this.onSurfaceVariant = Color.parseColor("#C4C6D0");
                this.outlineVariant = Color.parseColor("#44474E");
            } else {
                this.surface = Color.parseColor("#F9F9FF");
                this.surfaceContainerLow = Color.parseColor("#F3F3FA");
                this.surfaceContainer = Color.parseColor("#EDEDF4");
                this.surfaceContainerHigh = Color.parseColor("#E7E8EE");
                this.primary = Color.parseColor("#415F91");
                this.onPrimary = Color.WHITE;
                this.primaryContainer = Color.parseColor("#D6E3FF");
                this.onPrimaryContainer = Color.parseColor("#001B3E");
                this.secondaryContainer = Color.parseColor("#DAE2F9");
                this.onSecondaryContainer = Color.parseColor("#131C2B");
                this.tertiary = Color.parseColor("#705575");
                this.onSurface = Color.parseColor("#191C20");
                this.onSurfaceVariant = Color.parseColor("#44474E");
                this.outlineVariant = Color.parseColor("#C4C6D0");
            }
        }

        if (dark) {
            this.success = Color.parseColor("#81C784");
            this.successContainer = Color.parseColor("#1B3B24");
            this.onSuccessContainer = Color.parseColor("#B9F6CA");
            this.warning = Color.parseColor("#FFB74D");
            this.errorContainer = Color.parseColor("#5C1919");
            this.onErrorContainer = Color.parseColor("#FFDAD6");
        } else {
            this.success = Color.parseColor("#2E7D32");
            this.successContainer = Color.parseColor("#D7F5DC");
            this.onSuccessContainer = Color.parseColor("#0B3B13");
            this.warning = Color.parseColor("#E65100");
            this.errorContainer = Color.parseColor("#FFDAD6");
            this.onErrorContainer = Color.parseColor("#410002");
        }
    }

    public static MaterialYouPalette of(Context ctx) {
        return new MaterialYouPalette(ctx);
    }

    public static int withAlpha(int color, float alpha) {
        int a = Math.max(0, Math.min(255, Math.round(alpha * 255f)));
        return (color & 0x00FFFFFF) | (a << 24);
    }

    public static int blend(int c1, int c2, float ratio) {
        float inv = 1f - ratio;
        int r = Math.round(Color.red(c1) * inv + Color.red(c2) * ratio);
        int g = Math.round(Color.green(c1) * inv + Color.green(c2) * ratio);
        int b = Math.round(Color.blue(c1) * inv + Color.blue(c2) * ratio);
        return Color.rgb(r, g, b);
    }
}
