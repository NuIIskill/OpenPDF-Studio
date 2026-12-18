package com.openpdfstudio.android;

import android.app.Activity;
import android.os.Build;
import android.view.HapticFeedbackConstants;

/** Short pulses under the finger. Android leaves them out where the user switched them off. */
public final class Touch {
    private Touch() { }

    // The order of Feel::Pulse.
    private static final int PRESS = 0, STEP = 1, HOLD = 2, DONE = 3, FAIL = 4;

    public static void pulse(Activity activity, int kind) {
        activity.runOnUiThread(() ->
            activity.getWindow().getDecorView().performHapticFeedback(constant(kind)));
    }

    private static int constant(int kind) {
        boolean named = Build.VERSION.SDK_INT >= 30;
        switch (kind) {
            case STEP: return HapticFeedbackConstants.CLOCK_TICK;
            case HOLD: return HapticFeedbackConstants.LONG_PRESS;
            case DONE: return named ? HapticFeedbackConstants.CONFIRM : HapticFeedbackConstants.VIRTUAL_KEY;
            case FAIL: return named ? HapticFeedbackConstants.REJECT : HapticFeedbackConstants.LONG_PRESS;
            default:   return HapticFeedbackConstants.VIRTUAL_KEY;
        }
    }
}
