#pragma once

// How a mod car's body differs from its body car's model (formats/db/mod_cars.h): the borrowed model stretched to the car's
// dimensions ([car] fit_body), or a body of the mod's own (binary glTF, [model]) drawn in its place in that model, with the
// body car's wheels, lamps, shadows, driver and camera places (CarVisual::Options::mod_body).

#include "gt4r/base/types.h"
#include "gt4r/race/exhaust_flames.h"
#include "gt4r/settings/mod_car_adjust.h"
#include "formats/model/car_model.h"
#include "formats/model/gltf.h"

#include <array>
#include "race/car_lamp_list.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gt4r::db {
class SpecDb;
}

namespace gt4r::race {

struct ModCarBody {
    struct ExhaustSpec {
        std::array<float, 3> pos{0, 0, 0};  // glTF frame (m, origin on ground, front +z)
        std::array<float, 3> dir{0, 0, -1}; // glTF frame
    };
    struct WingSpec {
        std::array<float, 3> pos{0, 0, 0}; // glTF frame (m, origin on ground, front +z)
        float width = 1.4f;                // m
    };
    std::optional<gt3r::BodyFit> fit;             // the borrowed body (and its shadow, lamps, camera places) stretched
    std::optional<gt3r::BodyFit> donor_fit;       // donor-to-mod dimension fit for camera mounts, sparks, fallback exhaust/wing on own GLB
    std::shared_ptr<const Bytes> glb;             // a body of its own: the model's body at every level of detail
    std::string glb_path;
    std::optional<std::array<float, 3>> paint;    // its paint materials' color (0..1): the paint chosen of [paints]
    float lower = 0;                              // m: [model] lower_mm (+ Settings -> Mods body_lower_mm)
    std::array<float, 3> body_offset{};           // m: additional (x, y, z) offset from Settings -> Mods
    std::vector<ExhaustEnd> exhaust_overrides;    // non-empty: Settings -> Mods overrides donor/GLB exhaust ends
    gt3r::race::ModLamps lamps; // [lamps]: the body of its own's lamp glows (race/car_lamp_list.h)
    std::vector<ExhaustSpec> exhausts;            // [model] exhaust: exhaust ends in glTF frame
    std::optional<WingSpec> wing;                 // [model] wing: fitted wing mount and width in glTF frame
    bool no_driver = false;                       // [model] driver = no: the driver figure left out
    std::vector<gt3r::GlbMaterialSettings> materials; // [material.<name>]: its materials' lighting and reflections
    std::optional<gt4r::settings::ModCarAdjust> adjust; // per-car Settings -> Mods overrides
    // What tells two bodies apart (the race keeps one model of each).
    std::string key() const;
};

// A mod car's default rim ([model] wheel), unless a menu, entry or saved equipment fits another.
// Empty for a disc car or a mod with no default: the body car's own rims.
std::string mod_car_wheel(db::SpecDb& db, const std::string& label, const std::string& fitted = {});

// A mod car's body for the menus' model (`menu`) or a race's at a time of day (0 day, 1 evening, 2 night), in paint `paint`
// (the menus' number); none for a disc car or a mod car drawn as its body car is. Reads the .glb.
std::optional<ModCarBody> mod_car_body(db::SpecDb& db, const std::string& label, bool menu, int time_of_day, int paint,
                                       const gt3r::IniDocument* config = nullptr);

} // namespace gt4r::race
