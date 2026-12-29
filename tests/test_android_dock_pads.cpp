// A handheld console on its dock (the engine's input/input_manager.h, patches/engine/zzzzz-android-dock-pads.patch).
#include "test_framework.h"

#include "input/input_manager.h"

// The controller just connected or pressed is player 1's on Automatic; not in a named one's place, a wheel's or a second player's.
TEST(dock_gamepad_takes_over) {
    CHECK(gt3r::gamepad_takes_over(true, false, false, false));
    CHECK(!gt3r::gamepad_takes_over(false, false, false, false));
    CHECK(!gt3r::gamepad_takes_over(true, true, false, false));
    CHECK(!gt3r::gamepad_takes_over(true, false, true, false));
    CHECK(!gt3r::gamepad_takes_over(true, false, false, true));
}

// The console's own motor is still while another controller than its own drives.
TEST(dock_console_stays_still) {
    CHECK(gt3r::use_phone_vibrator(true, 0, false));
    CHECK(!gt3r::use_phone_vibrator(true, 0, false, true));
    CHECK(!gt3r::use_phone_vibrator(true, 0, true, true));
}
