package com.openpdfstudio.android;

import android.app.Activity;
import android.graphics.drawable.ColorDrawable;
import android.os.Build;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsetsController;
import android.view.WindowManager;

/** The strips of the screen around Qt's surface. */
public final class Surroundings {
    private Surroundings() { }

    /** Gives the strips the colour of the app's bars, and the clock one that shows on it. */
    public static void paint(Activity activity, int colour, boolean dark) {
        activity.runOnUiThread(() -> {
            Window window = activity.getWindow();
            window.setBackgroundDrawable(new ColorDrawable(colour));
            if (Build.VERSION.SDK_INT < 35) {  // later ones let the background show through
                window.setStatusBarColor(colour);
                window.setNavigationBarColor(colour);
            }
            if (Build.VERSION.SDK_INT >= 30) {
                int light = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                          | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
                WindowInsetsController bars = window.getInsetsController();
                if (bars != null) bars.setSystemBarsAppearance(dark ? 0 : light, light);
            } else {
                int light = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
                View decor = window.getDecorView();
                int flags = decor.getSystemUiVisibility();
                decor.setSystemUiVisibility(dark ? flags & ~light : flags | light);
            }
        });
    }

    /** Leaves the screen on while nobody touches it. */
    public static void keepAwake(Activity activity, boolean on) {
        int awake = WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON;
        activity.runOnUiThread(() -> activity.getWindow().setFlags(on ? awake : 0, awake));
    }

    private static double scale = 0;

    /**
     * Keeps Qt's surface at a size that is a whole number of points. Qt rounds any
     * other size and then leaves out a row of pixels in the middle of the picture.
     */
    public static void keepWholePoints(Activity activity, double pixelsPerPoint) {
        activity.runOnUiThread(() -> {
            ViewGroup content = activity.findViewById(android.R.id.content);
            if (content == null || content.getChildCount() == 0) return;
            View root = content.getChildAt(0);
            if (scale == 0)
                root.addOnLayoutChangeListener((view, l, t, r, b, ol, ot, or, ob) -> trim(content, view));
            scale = pixelsPerPoint;
            trim(content, root);
        });
    }

    private static void trim(ViewGroup content, View root) {
        int right  = spare(root.getWidth() + content.getPaddingRight());
        int bottom = spare(root.getHeight() + content.getPaddingBottom());
        if (right == content.getPaddingRight() && bottom == content.getPaddingBottom()) return;
        content.post(() -> content.setPadding(0, 0, right, bottom));
    }

    private static int spare(int size) {
        for (int less = 0; less <= scale && less < size; ++less) {
            long points = Math.round((size - less) / scale);
            if (Math.round(points * scale) == size - less) return less;
        }
        return 0;
    }
}
