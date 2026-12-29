#include "gt4r/menu/power_parts.h"

#include "gt4r/script/vm.h"

#include <string>

namespace gt4r::menu {

namespace {

using script::Args;
using script::Value;
using script::Vm;

// The function `name` of the module or widget at `path` replaced, when the script made one there.
void replace(Vm& vm, const std::string& path, const char* name, script::NativeFunction with) {
    if (vm.lookup(path + "::" + name).kind != script::Kind::Function) return;
    if (const std::shared_ptr<script::Reference> slot = vm.member(vm.lookup(path), name)) slot->set(vm, Vm::native(name, std::move(with)));
}

} // namespace

void stack_power_parts(Vm& vm) {
    // set_parts_consistent(car, type, category): the part; a front tire (25) with its rear one (26) and its wheels, as the disc's.
    replace(vm, "GTmodeProject::TuningApplyRoot", "set_parts_consistent", [](Vm& v, const Value&, Args a) {
        if (a.size() < 3) return Value{};
        const Value car = a[0], part[2] = {a[1], a[2]}, rear[2] = {Value::integer(26), a[2]};
        v.call(v.attribute(car, "setParts"), part);
        if (script::value_int(part[0]) == 25) v.call(v.attribute(car, "setParts"), rear), v.call(v.attribute(car, "syncWheel"), {});
        return Value{};
    });
    // onValueChanged(context, category) of the settings page's three lists.
    struct List {
        const char* path;
        int type;
    };
    for (const List& l : {List{"VBox0::NATUNE", 13}, List{"VBox1::TURBINEKIT", 14}, List{"VBox1::SUPERCHARGER", 28}})
        replace(vm, std::string("SettingProject::SettingRoot::ScrollWindow::clip::space::") + l.path + "::OptionMenu", "onValueChanged",
                [type = l.type](Vm& v, const Value&, Args a) {
                    if (a.size() < 2) return Value{};
                    const Value part[2] = {Value::integer(type), a[1]};
                    v.call(v.attribute(v.lookup("SettingProject::current_car"), "changeParts"), part);
                    v.call(v.lookup("SettingProject::SettingRoot::reflect_info"), {});
                    return Value{};
                });
}

} // namespace gt4r::menu
