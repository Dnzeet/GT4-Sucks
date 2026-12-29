package org.gt4revisited.gt4r;

import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.view.InputDevice;

import org.gt3revisited.gt3r.GT3Activity;

/** GT4 R-Spec's activity on the shared engine's SDL activity. */
public class GT4Activity extends GT3Activity {
    @Override
    protected String joinLinkScheme() {
        return "gt4r";
    }

    @Override
    protected Class<?> deviceTestActivity() {
        return GT4DeviceTestActivity.class;
    }

    /**
     * Whether the gamepad of this name is an external one on a handheld console: the console has controls of its own, or is
     * shown on a second screen (its dock's, which may hide them). A phone in a clip-on controller is neither. Called from the
     * engine's input (patches/engine/zzzzz-android-dock-pads.patch): the console's own motor stays still then.
     */
    public boolean drivenFromOutside(String name) {
        if (Build.VERSION.SDK_INT < 29) return secondScreen();
        boolean external = false, own = false;
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);
            if (device == null || device.isVirtual() || !device.supportsSource(InputDevice.SOURCE_GAMEPAD)) continue;
            if (!device.isExternal()) own = true;
            else if (name.equals(device.getName())) external = true;
        }
        return secondScreen() || (external && own);
    }

    private boolean secondScreen() {
        DisplayManager displays = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
        return displays != null && displays.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION).length > 0;
    }
}
