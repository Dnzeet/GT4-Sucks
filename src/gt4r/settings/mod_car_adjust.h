#pragma once

// Per-mod-car visual model adjustments (exhaust flame positions, lamp glow positions/scales,
// and body offsets), stored in `config.ini` under `[mod_car.<label>]` and edited from
// Settings -> Mods.

#include "base/config.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace gt4r::settings {

struct LampGroupAdjust {
    float spread_x_mm = 0.0f; // symmetrical width expansion from center (mm)
    float offset_y_mm = 0.0f; // vertical shift (mm, + up)
    float offset_z_mm = 0.0f; // longitudinal shift (mm, + rear)
    float scale = 1.0f;       // glow/halo size multiplier

    bool is_default() const;
};

struct ExhaustTipAdjust {
    std::array<float, 3> pos{0.0f, 0.35f, 2.0f}; // metres in car frame: +x right, +y up, +z rear
    std::array<float, 3> dir{0.0f, 0.0f, 1.0f};  // flame direction in car frame
};

struct ModCarAdjust {
    // Body / model
    float body_lower_mm = 0.0f;    // additional vertical drop (mm)
    float body_offset_x_mm = 0.0f; // lateral shift (mm, + right)
    float body_offset_z_mm = 0.0f; // longitudinal shift (mm, + rear)

    // Exhaust
    bool exhaust_override = false;
    int exhaust_tips = 2;       // 1 .. 4
    bool exhaust_mirror = true; // mirror tip 0 -> tip 1 (and tip 2 -> tip 3 when tips == 4)
    std::array<ExhaustTipAdjust, 4> exhausts = {{
        {{0.35f, 0.35f, 2.0f}, {0.0f, 0.0f, 1.0f}},
        {{-0.35f, 0.35f, 2.0f}, {0.0f, 0.0f, 1.0f}},
        {{0.25f, 0.35f, 2.0f}, {0.0f, 0.0f, 1.0f}},
        {{-0.25f, 0.35f, 2.0f}, {0.0f, 0.0f, 1.0f}},
    }};

    // Lamps (0: head, 1: tail, 2: brake)
    bool lamps_override = false;
    std::array<LampGroupAdjust, 3> lamps{};

    bool any_body() const;
    bool any_lamps() const;
    bool any() const;
    std::string key() const;
};

// Loads `[mod_car.<lowercase_label>]` from `cfg` (returns defaults when absent).
ModCarAdjust load_mod_car_adjust(const gt3r::IniDocument& cfg, std::string_view label);
// Writes `[mod_car.<lowercase_label>]` to `cfg` (or removes the section when `!adj.any()`).
void save_mod_car_adjust(gt3r::IniDocument& cfg, std::string_view label, const ModCarAdjust& adj);
// Removes `[mod_car.<lowercase_label>]` from `cfg`.
void clear_mod_car_adjust(gt3r::IniDocument& cfg, std::string_view label);
// Lists all car labels that currently have a saved `[mod_car.<label>]` section.
std::vector<std::string> list_adjusted_mod_cars(const gt3r::IniDocument& cfg);

// Expands `adj.exhausts` up to `adj.exhaust_tips`, applying L/R symmetry when `adj.exhaust_mirror` is true.
std::vector<ExhaustTipAdjust> effective_exhausts(const ModCarAdjust& adj);

} // namespace gt4r::settings
