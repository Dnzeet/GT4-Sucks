// gt4tool modcar <disc> <folder> [disc:<label> ...]: the mod cars of a mods folder (or of one mod) as the game loads them,
// each with what is wrong in its file and its sounds, the parts it comes with and the tune shop sells, and the figures the race builds of it next to the disc cars named.

#include "gt4r/audio/mod_car_sound.h"
#include "gt4r/disc/disc.h"
#include "gt4r/formats/db/mod_cars.h"
#include "gt4r/sim/car_spec.h"

#include "base/file.h"
#include "vfs/vfs.h"

#include <cstdio>
#include <string>
#include <vector>

namespace gt4r::tool {

namespace {

void figures(db::SpecDb& sdb, const sim::Program& program, const std::string& label, const std::string& name) {
    sim::Equipment eq;
    if (!sim::stock_car(sdb, program, label, eq)) return void(std::printf("  %-32s not built\n", label.c_str()));
    sim::Spec s;
    sim::build_spec(sdb, program, eq, 0, s);
    const sim::SpecFigures f = sim::spec_figures(s);
    std::printf("  %-32s %-28s %5d kg %6.1f PS @ %5d  %5.1f kgfm @ %5d  limit %5d  %d gears  tires %.3f / %.3f m\n", label.c_str(), name.c_str(), s.weight_kg(),
                double(f.ps), f.power_rpm, double(f.kgfm), f.torque_rpm, f.rev_limit_rpm, s.gears(), double(f.tire_radius[0]), double(f.tire_radius[1]));
}

// The parts it comes with (its standard ones left out) and those the tune shop sells for it, by the names [parts] takes.
void parts(db::SpecDb& sdb, const std::string& label) {
    sim::Equipment eq;
    const db::Labels* cars = sdb.labels("GENERIC_CAR");
    const std::optional<u32> id = cars ? cars->id(label) : std::nullopt;
    const std::optional<Bytes> file = id ? sdb.car_file(*id) : std::nullopt;
    if (!file || !sim::stock_equipment(sdb, label, eq)) return;
    std::string stock, shop;
    const db::ModCarExtraParts* extra = sdb.extra_parts(*id);
    for (const db::FitEntry& e : db::read_fits(*file)) {
        bool fitted = false;
        for (u32 slot = sim::Equipment::Brake; slot <= sim::Equipment::Supercharger; slot += 8) fitted = fitted || u64(eq.part(slot)) == e.code;
        const bool tire = e.type() == 25 || e.type() == 26;
        if (fitted && (e.category() || tire)) stock += " " + db::part_item_name(e.type(), e.category());
        if (e.type() == 26 || e.rest[1] == db::FitEntry::kNotSold || (e.category() == 0 && !tire)) continue;
        if (!fitted) shop += " " + db::part_item_name(e.type(), e.category());
    }
    if (eq.b(sim::Equipment::GripAdd)) stock += " rig_on";
    else if (!extra || extra->stiffness_sold) shop += " rig_on";
    std::printf("  comes with:%s\n  tune shop:%s\n", stock.empty() ? " standard parts" : stock.c_str(), shop.empty() ? " nothing" : shop.c_str());
}

int sounds(const db::ModCarDef& d) {
    int bad = 0;
    const std::pair<const char*, const std::string*> files[] = {{"engine", &d.sounds.engine}, {"exhaust", &d.sounds.exhaust},
        {"exhaust_1", &d.sounds.exhaust_by[0]}, {"exhaust_2", &d.sounds.exhaust_by[1]}, {"exhaust_3", &d.sounds.exhaust_by[2]},
        {"turbo", &d.sounds.turbo}, {"blow_off", &d.sounds.blow_off}, {"gear_whine", &d.sounds.gear_whine},
        {"backfire", &d.sounds.backfire[0]}, {"backfire_2", &d.sounds.backfire[1]}};
    for (const auto& [key, file] : files) {
        if (file->empty()) continue;
        std::string why = "plays";
        try {
            const std::optional<Bytes> b = gt3r::read_host_file(d.file_path(*file));
            if (!b) throw FormatError("not read");
            audio::check_mod_car_sound(*b, *file, std::string(key).rfind("e", 0) == 0);
        } catch (const std::exception& e) {
            why = std::string("WRONG: ") + e.what(), ++bad;
        }
        std::printf("  sound %s: %s: %s\n", key, file->c_str(), why.c_str());
    }
    return bad;
}

} // namespace

int cmd_modcar(Disc& disc, const std::vector<std::string>& args) {
    if (args.empty()) {
        std::fprintf(stderr, "usage: gt4tool modcar <disc> <mods folder | a mod's folder> [disc:<label> ...]\n");
        return 2;
    }
    // The car files: <folder>/cars/*.ini, else <folder>/<mod>/cars/*.ini.
    std::string list;
    std::string root = args[0];
    while (root.size() > 1 && (root.back() == '/' || root.back() == '\\')) root.pop_back();
    auto add_mod = [&](const std::string& dir, const std::string& id) {
        for (const std::string& f : gt3r::list_host_dir(dir + "/cars"))
            if (f.size() > 4 && f.compare(f.size() - 4, 4, ".ini") == 0) list += id + "\t" + dir + "/cars/" + f + "\n";
    };
    add_mod(root, root.substr(root.find_last_of("/\\") + 1));
    if (list.empty())
        for (const std::string& m : gt3r::list_host_dir(root)) add_mod(root + "/" + m, m);
    gt3r::Volume* vol = &disc.volume();
    db::SpecDb sdb(
        [vol, list](const std::string& path) -> std::optional<Bytes> {
            if (path == "mods/.cars") return Bytes(list.begin(), list.end());
            const gt3r::Volume::Entry* e = vol->find(path);
            return e ? std::optional<Bytes>(vol->read(*e)) : std::nullopt;
        },
        [vol](const std::string& dir) { return vol->list_dir(dir); }, "american");
    const db::ModCars& mods = sdb.mod_cars();
    if (mods.empty()) std::printf("no car files under %s\n", root.c_str());
    const sim::Program program = sim::Program::load(disc);
    int bad = 0;
    for (const db::ModCarStatus& s : mods.statuses()) {
        std::printf("%s (%s, %s)\n", s.label.c_str(), s.mod.c_str(), s.file.c_str());
        for (const std::string& w : s.warnings) std::printf("  warning: %s\n", w.c_str());
        if (!s.loaded()) {
            std::printf("  not loaded: %s\n", s.error.c_str());
            ++bad;
            continue;
        }
        std::printf("  donor %s\n", s.donor.c_str());
        figures(sdb, program, s.label, s.name);
        figures(sdb, program, s.donor, "(its donor)");
        parts(sdb, s.label);
        if (const db::ModCarDef* d = mods.def(s.label)) bad += sounds(*d);
    }
    for (size_t i = 1; i < args.size(); ++i)
        if (args[i].rfind("disc:", 0) == 0) figures(sdb, program, args[i].substr(5), "");
    return bad ? 1 : 0;
}

} // namespace gt4r::tool
