package com.openpdfstudio.android;

import android.app.Activity;
import android.content.Context;
import android.media.AudioAttributes;
import android.os.Build;
import android.os.VibrationAttributes;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.VibratorManager;
import android.provider.Settings;
import android.view.HapticFeedbackConstants;

/**
 * Short pulses under the finger, left out where the user switched touch vibration off.
 * Samsung plays nothing for a view's haptic feedback, so they go to the vibrator as touch feedback.
 */
public final class Touch {
    private Touch() { }

    // The order of Feel::Pulse.
    private static final int PRESS = 0, STEP = 1, HOLD = 2, DONE = 3, FAIL = 4;

    public static void pulse(Activity activity, int kind) {
        if (Build.VERSION.SDK_INT < 29) {
            activity.runOnUiThread(() ->
                activity.getWindow().getDecorView().performHapticFeedback(constant(kind)));
            return;
        }
        if (!wanted(activity)) return;
        Vibrator vibrator = vibrator(activity);
        if (vibrator == null || !vibrator.hasVibrator()) return;
        VibrationEffect effect = VibrationEffect.createPredefined(effect(kind));
        if (Build.VERSION.SDK_INT >= 33)
            vibrator.vibrate(effect, VibrationAttributes.createForUsage(VibrationAttributes.USAGE_TOUCH));
        else
            vibrator.vibrate(effect, new AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_ASSISTANCE_SONIFICATION).build());
    }

    // Before Android 13 the vibrator does not look at it.
    private static boolean wanted(Context context) {
        return Settings.System.getInt(context.getContentResolver(),
                Settings.System.HAPTIC_FEEDBACK_ENABLED, 1) != 0;
    }

    private static Vibrator vibrator(Context context) {
        if (Build.VERSION.SDK_INT >= 31) {
            VibratorManager manager = context.getSystemService(VibratorManager.class);
            return manager == null ? null : manager.getDefaultVibrator();
        }
        return context.getSystemService(Vibrator.class);
    }

    // What Android plays for the matching feedback constant.
    private static int effect(int kind) {
        switch (kind) {
            case STEP: return VibrationEffect.EFFECT_TICK;
            case HOLD: return VibrationEffect.EFFECT_HEAVY_CLICK;
            case FAIL: return VibrationEffect.EFFECT_DOUBLE_CLICK;
            default:   return VibrationEffect.EFFECT_CLICK;
        }
    }

    private static int constant(int kind) {
        switch (kind) {
            case STEP: return HapticFeedbackConstants.CLOCK_TICK;
            case HOLD: case FAIL: return HapticFeedbackConstants.LONG_PRESS;
            default:   return HapticFeedbackConstants.VIRTUAL_KEY;
        }
    }
}
