#pragma once
// An NA tune, a turbine kit and a supercharger fitted together. The disc's scripts take the other two off when one is fitted, in
// the tune shop (gtmode's TuningApplyRoot, which also reckons the power before and after) and on the car's settings page
// (setting's SettingRoot), so a car had the last one's power alone. Here each is fitted beside the others, and the engine takes
// every one's factors (sim/car_spec.cpp). Each comes off on the settings page.

namespace gt4r::script {
class Vm;
}

namespace gt4r::menu {

// Once a project's scripts have run: the functions that fit one of the three, where the project has them.
void stack_power_parts(script::Vm& vm);

} // namespace gt4r::menu
