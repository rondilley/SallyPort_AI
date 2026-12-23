/*
 * SallyActivity.java - the Android activity of a SallyPort port (FR-07).
 *
 * SDL3 is linked statically into libmain.so, so the APK has no libSDL3.so.
 * The SDL3 default loads "SDL3" and then "main". This class loads only
 * "main", which holds SDL3, the runtime, libsally and the translated code.
 *
 * FR-56a: the class also finds the real input devices. A real keyboard
 * removes the touch keyboard, and a real game controller or joystick removes
 * the touch stick and fire (platform/sp_sdl.c reads sallyInputDevices). The
 * devices can be USB, Bluetooth or network input devices: Android shows
 * each one as an InputDevice. A listener updates the result when a device
 * comes, goes or changes.
 */
package org.sallyport.app;

import android.content.pm.PackageManager;
import android.hardware.input.InputManager;
import android.os.Bundle;
import android.view.InputDevice;

import org.libsdl.app.SDLActivity;

public class SallyActivity extends SDLActivity implements InputManager.InputDeviceListener {
    /* The same bits as the DEV_* bits in sp_sdl.c. */
    private static final int DEV_KEYBOARD = 1;
    private static final int DEV_CONTROLLER = 2;
    private static final int DEV_NO_TOUCH = 4; /* no touchscreen: a TV or a projector */

    private static volatile int sDevices;
    private static volatile boolean sNoTouch;
    private InputManager mInputManager;

    @Override
    protected String[] getLibraries() {
        return new String[] { "main" };
    }

    /* Called from the native thread (sp_sdl.c). */
    public static int sallyInputDevices() {
        return sDevices | (sNoTouch ? DEV_NO_TOUCH : 0);
    }

    /* A keyboard with letters. The buttons of the tablet (power, volume, the
     * touch screen and the pen) are KEYBOARD_TYPE_NON_ALPHABETIC. Some real
     * keyboards also have the JOYSTICK source (a Bluetooth AK820 has
     * KEYBOARD | DPAD | MOUSE | JOYSTICK): they are keyboards. */
    static boolean isKeyboard(InputDevice d) {
        return (d.getSources() & InputDevice.SOURCE_KEYBOARD) == InputDevice.SOURCE_KEYBOARD
                && d.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC;
    }

    /* A game controller or joystick: a device with the GAMEPAD source, or a
     * JOYSTICK device that is not a keyboard with letters. A device with
     * only direction keys (SOURCE_DPAD, a TV remote) is not a controller. */
    static boolean isController(InputDevice d) {
        int s = d.getSources();
        if ((s & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD)
            return true;
        return (s & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK && !isKeyboard(d);
    }

    private static void updateDevices() {
        int bits = 0;
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice d = InputDevice.getDevice(id);
            /* The virtual keyboard of the system has id -1. */
            if (d == null || id < 0 || d.isVirtual())
                continue;
            if (isController(d))
                bits |= DEV_CONTROLLER;
            if (isKeyboard(d))
                bits |= DEV_KEYBOARD;
        }
        sDevices = bits;
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        sNoTouch = !getPackageManager().hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN);
        updateDevices();
        super.onCreate(savedInstanceState);
        mInputManager = (InputManager) getSystemService(INPUT_SERVICE);
        if (mInputManager != null)
            mInputManager.registerInputDeviceListener(this, null);
        updateDevices();
    }

    @Override
    protected void onResume() {
        super.onResume();
        updateDevices();
    }

    @Override
    protected void onDestroy() {
        if (mInputManager != null)
            mInputManager.unregisterInputDeviceListener(this);
        super.onDestroy();
    }

    @Override
    public void onInputDeviceAdded(int deviceId) {
        updateDevices();
    }

    @Override
    public void onInputDeviceRemoved(int deviceId) {
        updateDevices();
    }

    @Override
    public void onInputDeviceChanged(int deviceId) {
        updateDevices();
    }
}
