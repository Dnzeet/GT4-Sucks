#pragma once

// The app's car picker, shared by every page that lets the player choose any car (Quick race, Custom race, the online lobby): the
// disc's cars by maker, or every car by name, then the car's colors. Names, makers and colors are the disc's own (the menus'
// texts and the car database, read by the code the game uses: menu/save_editor.h), on Gran Turismo 4's discs and Prologue's.
//
//   std::shared_ptr<CarCatalog> cars = CarCatalog::of(app);            // once per disc; throws FormatError without one
//   app.push(make_car_picker(app, cars, {"Your car", now}, [](const PickedCar& c) { ... }));
//
// The picker is a screen of its own over the page that opened it: Cross on a car, then on a color, calls `chosen` and closes it;
// Triangle steps back (from the makers it closes without a choice). Pad, keyboard, mouse and touch as the app's other pages.

#include "gt4r/base/types.h"
#include "gt4r/menu/runtime.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace gt3r {
class IniDocument;
}

namespace gt4r {

class App;
class Screen;

// Whether the app's pages can show the text: their font's Latin letters and the disc's own (disc_letters.h). The pages take the
// database's American names (which every disc has) or names made of labels for what they cannot show.
bool can_show(std::string_view text);

struct PickedCar {
    std::string label; // the car's label in the database ("ka_01")
    int paint = 0;     // its color by index (the car's paints as the menus count them)
};

class CarCatalog {
public:
    struct Paint {
        std::string name;
        std::array<u8, 3> rgb{};
    };
    struct Car {
        std::string label, name, maker; // the maker as the menus name it ("Toyota"); "" when the disc names none
        std::string maker_key;          // its key ("toyota": Arcade's car lists' names)
        int year = 0;
        u32 price = 0;
        // The car's figures as sold, from its database rows (GENERIC_CAR, ENGINE, CHASSIS, DRIVETRAIN,
        // BRAKE, RACINGMODIFY; docs/formats/database.md), read once with the catalog for the picker's
        // search filters and performance bars. -1 / 0: the disc does not give it (Prologue, a mod car
        // without the rows).
        int category = -1;   // GENERIC_CAR +0x11 mod 100: 0 normal, 1 racing, 2 tuning, 3 concept
        int drivetrain = -1; // DRIVETRAIN +0x10: 0 FR, 1 FF, 2 4WD, 3 MR, 4 RR
        int catalog_ps = 0;  // ENGINE +0x1A, PS as catalogued
        int weight_kg = 0;   // CHASSIS +0x06
        int grip_front = 0, grip_rear = 0;   // CHASSIS +0x0E / +0x10, per mille of the axle's tire grip
        int front_weight_pct = 0;            // CHASSIS +0x1C
        int brake_front = 0, brake_rear = 0; // BRAKE +0x03 / +0x04, brake torque per wheel (x 98 N m)
        int downforce = 0;                   // RACINGMODIFY front + rear default downforce (+0x0F + +0x12)
        const char* layout() const;          // "FR" / "FF" / "4WD" / "MR" / "RR", "" when unknown
        bool race_car() const { return category == 1; }
    };
    // The catalog of the app's disc, read once and kept while that disc is open.
    static std::shared_ptr<CarCatalog> of(App& app);

    const std::vector<Car>& cars() const { return cars_; } // the disc's order
    const Car* find(const std::string& label) const;
    // The one stock-power figure shown and filtered on everywhere (list rows, the preview panel, the max-power filter, the
    // lobby's cards when they have none of their own), in PS to a hundredth: the car's power as it is built (its showroom peak,
    // stats()), which the cards, the host's power limit and GT mode's garage go by. Not the catalogued PS, which can be far
    // from it (AMG Mercedes CLK-LM '98: catalogued 600 HP, built 786 HP): that only when the car cannot be built here.
    // A garage car's own figure, its parts and its engine's and oil's condition counted, is CarPickerOptions::GarageCar's.
    float display_ps(const Car& car) const;
    float display_ps(const std::string& label) const; // 0: no such car, or no figure at all
    // Works out more cars' figures (stats()) for about `budget_us`, so that a list of them all opens at once: every frame of a
    // page that may show one. True when all are known.
    bool warm(int budget_us) const;
    // The course page a course is on ("World Circuits"), as Gran Turismo mode's halls list it, the mods' courses too; "" for one on none.
    std::string course_page(const std::string& label) const;
    std::string name(const std::string& label) const; // the label itself when the disc has no such car
    const std::vector<Paint>& paints(const std::string& label); // read when first asked; at least one

    // The highlighted car's figures for the picker's preview panel, worked out from this disc's own database and
    // program (sim::Showroom on the car as sold) and kept once read. Power is the showroom car's peak in PS,
    // the displayed stock power (display_ps above);
    // top_speed_kmh is the converter's estimated top speed (P +0xFD8), not a catalogue claim. Either is 0 when
    // the disc's data does not give it (Prologue, or a car the showroom cannot build).
    struct Stats {
        float power_ps = 0;
        float top_speed_kmh = 0;
        float torque_kgfm = 0; // the showroom car's peak torque
        float weight_kg = 0;   // the showroom car's weight (the spec's, with ballast)
        float evaluation = 0;  // the converter's evaluation, in (0, 1] (sim/showroom.h)
    };
    Stats stats(const std::string& label) const;

    struct Impl;
    ~CarCatalog();

private:
    CarCatalog() = default;
    std::vector<Car> cars_;
    std::vector<std::vector<Paint>> paints_;
    std::vector<bool> paints_read_;
    const Stats& stats_at(size_t car) const; // worked out when first asked
    mutable std::vector<Stats> stats_;
    mutable std::vector<bool> stats_read_;
    mutable size_t warmed_ = 0; // warm(): the cars before it are known
    std::unique_ptr<Impl> impl_;
};

struct CarPickerOptions {
    std::string title = "Choose a car"; // the page's
    PickedCar now;                       // shown first (its maker's list, its color)
    // Which cars may be chosen (null: all); the others are not listed.
    std::function<bool(const CarCatalog::Car&)> allowed;
    bool colors = true; // a color page after the car (else paint 0, or now.paint when the car is now's)
    // The saved game's favorite cars (labels), shown with the picker's own favorites (below) in its
    // Favorites list and counted as favorites there. The online lobby passes its game's, so the
    // picker's favorites and the host rule's "each player's favorites" are the same cars.
    std::vector<std::string> favorites;
    // Garage cars (the online lobby's): shown under a Garage tab when garage_chosen is set. Choosing
    // one calls garage_chosen with its place in `garage` and closes the picker (no color page: a
    // garage car races in its own paint). `note` is the row's value ("" for the car's HP).
    struct GarageCar {
        std::string label;
        int paint = 0;
        std::string note;
        int slot = -1; // its place in the save's garage: a favorite garage car is kept by slot, car and paint
        // Its figures as built (tuned parts), shown in place of the catalog's stock ones (0: unknown, the catalog's).
        float power_ps = 0; // (with its fraction: rounded once, in the unit shown)
        int weight_kg = 0;
        float top_speed_kmh = 0, torque_kgfm = 0;
    };
    std::vector<GarageCar> garage;
    std::function<void(int)> garage_chosen;
    // Called every frame while the picker is shown (the page under it does not run then); false closes it without a choice.
    std::function<bool(App&)> keep_open;
    // Called every frame too: true when the cars that may be chosen have changed (the online lobby's rules), the new `allowed`,
    // `garage` and `garage_chosen` put into the options it is given. The picker then lists them again.
    std::function<bool(CarPickerOptions&)> refresh;
    std::string remark; // a small line on every page of the picker ("": none)
};

// The menus' configuration for reading the disc's projects without running them (no data folder: nothing is written), in
// the disc's language when `project` has it.
menu::RuntimeConfig menus_config(App& app, const std::string& project);

std::unique_ptr<Screen> make_car_picker(App& app, std::shared_ptr<CarCatalog> cars, CarPickerOptions options, std::function<void(const PickedCar&)> chosen);

// The picker's own favorites, kept in the app's config ([car_picker] favorite_N / unfavorite_N: the
// cars marked in the picker, and saved-game favorites unmarked there, so the picker never writes the
// saved game). A car is a favorite when it is in the saved game's list or marked here, and not
// unmarked here. The lobby merges these into its favorites for the host rule, so both agree.
std::vector<std::string> picker_favorite_labels(const gt3r::IniDocument& config);
std::vector<std::string> picker_unfavorite_labels(const gt3r::IniDocument& config);
// Any of its lists there ([car_picker] <key>_1, _2 ...): favorite, unfavorite, favorite_garage ("label:paint:slot"), recent ("label:paint").
std::vector<std::string> picker_config_list(const gt3r::IniDocument& config, const char* key);
void set_picker_config_list(gt3r::IniDocument& config, const char* key, const std::vector<std::string>& values);
// `base` (the saved game's favorites) with the picker's marks applied, in order, without repeats.
std::vector<std::string> merged_favorites(const gt3r::IniDocument& config, const std::vector<std::string>& base);


// A maker's country by its key ("JP"; "" when not known).
std::string maker_country(const std::string& key);
// The estimated speed, acceleration, handling and braking of a car, 0 .. 1 (-1: the disc's data does not give it); `shown_ps`: its
// power when it is not the stock car's (a garage car's).
std::array<float, 4> car_performance(const CarCatalog& catalog, const CarCatalog::Car& car, const CarCatalog::Stats& stats, float shown_ps = -1);

} // namespace gt4r
