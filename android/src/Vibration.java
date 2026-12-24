package com.ywmaa.ywmaaengine;

import android.content.Context;
import android.media.AudioAttributes;
import android.os.Build;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.util.Log;

/** The phone's vibration, for platform_android_vibration.c. Needs the VIBRATE permission. */
@SuppressWarnings("deprecation")  // What replaced these calls needs newer Android versions.
public final class Vibration {
    // In the order of E_INPUT_HAPTIC. Before Android 10 there are only lengths.
    private static final long[] HAPTIC_MILLISECONDS = {10, 20, 40};

    private static Vibrator vibrator;
    // These say which of the user's vibration settings applies: touch feedback, or games and media.
    private static AudioAttributes touch, game;

    private Vibration() {}

    /** False if the device can't vibrate. */
    public static boolean start(Context context) {
        vibrator = (Vibrator) context.getSystemService(Context.VIBRATOR_SERVICE);
        touch = attributes(AudioAttributes.USAGE_ASSISTANCE_SONIFICATION);
        game = attributes(AudioAttributes.USAGE_GAME);
        return vibrator != null && vibrator.hasVibrator();
    }

    private static AudioAttributes attributes(int usage) {
        return new AudioAttributes.Builder().setUsage(usage).setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build();
    }

    public static boolean haptic(int haptic) {
        try {
            if (Build.VERSION.SDK_INT >= 29) {
                final int[] effects = {VibrationEffect.EFFECT_TICK, VibrationEffect.EFFECT_CLICK, VibrationEffect.EFFECT_HEAVY_CLICK};
                vibrator.vibrate(VibrationEffect.createPredefined(effects[haptic]), touch);
            } else {
                vibrator.vibrate(HAPTIC_MILLISECONDS[haptic], touch);
            }
            return true;
        } catch (RuntimeException error) {  // such as a manifest without the permission
            Log.e("YwmaaEngine", "Can't vibrate: " + error);
            return false;
        }
    }

    /** The strength is 0 to 1. Zero for either stops. */
    public static boolean vibrate(float strength, int milliseconds) {
        try {
            final int amplitude = Math.min(255, Math.round(strength * 255.0f));
            if (amplitude <= 0 || milliseconds <= 0) {
                vibrator.cancel();
            } else if (Build.VERSION.SDK_INT >= 26) {
                vibrator.vibrate(VibrationEffect.createOneShot(milliseconds, amplitude), game);
            } else {
                vibrator.vibrate(milliseconds, game);
            }
            return true;
        } catch (RuntimeException error) {
            Log.e("YwmaaEngine", "Can't vibrate: " + error);
            return false;
        }
    }
}
