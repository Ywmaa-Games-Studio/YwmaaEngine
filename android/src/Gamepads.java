package com.ywmaa.ywmaaengine;

import android.content.Context;
import android.hardware.input.InputManager;
import android.os.Build;
import android.os.CombinedVibration;
import android.os.Handler;
import android.os.Looper;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.VibratorManager;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;

import java.util.ArrayList;
import java.util.Arrays;

/** Which gamepads there are, and their rumble, for platform_gamepad_android.c. */
@SuppressWarnings("deprecation")  // What replaced these calls needs newer Android versions.
public final class Gamepads implements InputManager.InputDeviceListener {
    private static InputManager manager;
    private static Gamepads listener;

    private Gamepads() {}

    /** For each: id, vendor, product, one bit per axis, whether it can rumble. */
    private static native void nativeList(int[] numbers, String[] names);

    public static void start(Context context) {
        manager = (InputManager) context.getSystemService(Context.INPUT_SERVICE);
        listener = new Gamepads();
        // Listen before looking, so nothing is missed in between.
        manager.registerInputDeviceListener(listener, new Handler(Looper.getMainLooper()));
        list();
    }

    public static void stop() {
        manager.unregisterInputDeviceListener(listener);
    }

    @Override public void onInputDeviceAdded(int id) { list(); }
    @Override public void onInputDeviceRemoved(int id) { list(); }
    @Override public void onInputDeviceChanged(int id) { list(); }

    private static boolean isGamepad(InputDevice device) {
        return device != null && !device.isVirtual() && device.supportsSource(InputDevice.SOURCE_GAMEPAD)
                && device.supportsSource(InputDevice.SOURCE_JOYSTICK) && device.hasKeys(KeyEvent.KEYCODE_BUTTON_A)[0];
    }

    // On the main thread, and once on the engine's: one at a time, so an older list can't come last.
    private static synchronized void list() {
        final int[] ids = InputDevice.getDeviceIds();
        Arrays.sort(ids);  // so they keep their order from run to run
        final ArrayList<String> names = new ArrayList<>();
        final int[] numbers = new int[ids.length * 5];
        for (int id : ids) {
            final InputDevice device = InputDevice.getDevice(id);
            if (!isGamepad(device)) continue;
            int axes = 0;
            for (InputDevice.MotionRange range : device.getMotionRanges()) {
                if (range.isFromSource(InputDevice.SOURCE_JOYSTICK) && range.getAxis() < 32) axes |= 1 << range.getAxis();
            }
            final int at = names.size() * 5;
            numbers[at] = id;
            numbers[at + 1] = device.getVendorId();
            numbers[at + 2] = device.getProductId();
            numbers[at + 3] = axes;
            numbers[at + 4] = canRumble(device) ? 1 : 0;
            names.add(device.getName());
        }
        nativeList(numbers, names.toArray(new String[0]));
    }

    private static boolean canRumble(InputDevice device) {
        if (Build.VERSION.SDK_INT >= 31) return device.getVibratorManager().getVibratorIds().length > 0;
        return device.getVibrator().hasVibrator();
    }

    private static VibrationEffect effect(float strength, int milliseconds) {
        return VibrationEffect.createOneShot(milliseconds, Math.max(1, Math.min(255, Math.round(strength * 255.0f))));
    }

    /** Heavy and light motor, 0 to 1. Zero for both, or for the time, stops. */
    public static boolean rumble(int id, float low, float high, int milliseconds) {
        try {
            final InputDevice device = InputDevice.getDevice(id);
            if (device == null) return false;
            final boolean stop = milliseconds <= 0 || (low <= 0.0f && high <= 0.0f);
            if (Build.VERSION.SDK_INT >= 31) {
                final VibratorManager motors = device.getVibratorManager();
                final int[] ids = motors.getVibratorIds();
                if (ids.length == 0) return false;
                if (stop) {
                    motors.cancel();
                } else if (ids.length == 1) {
                    motors.vibrate(CombinedVibration.createParallel(effect(Math.max(low, high), milliseconds)));
                } else {
                    // The heavy one is first.
                    final CombinedVibration.ParallelCombination both = CombinedVibration.startParallel();
                    if (low > 0.0f) both.addVibrator(ids[0], effect(low, milliseconds));
                    if (high > 0.0f) both.addVibrator(ids[1], effect(high, milliseconds));
                    motors.vibrate(both.combine());
                }
                return true;
            }
            final Vibrator motor = device.getVibrator();
            if (stop) motor.cancel();
            else if (Build.VERSION.SDK_INT >= 26) motor.vibrate(effect(Math.max(low, high), milliseconds));
            else motor.vibrate(milliseconds);
            return true;
        } catch (RuntimeException error) {
            Log.e("YwmaaEngine", "Can't rumble: " + error);
            return false;
        }
    }
}
