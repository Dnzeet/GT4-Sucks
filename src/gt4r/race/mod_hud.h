#pragma once

// Mod HUDs: race displays of the mods' own, mods/<id>/huds/<name>.ini or huds/<name>/hud.ini (docs/MODDING.md "Mod HUDs"), chosen
// in Settings > Display > Race display. This is the file read into its parts, what their values and conditions come to, and the
// list of the active mods' HUDs; the drawing is the app's (app/race_hud.cpp). A HUD is only a layout: nothing of a mod's runs, and
// nothing of the race reads it.

#include "gt4r/base/types.h"

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gt3r {
struct ModInfo;
}

namespace gt4r::race {

// The race's numbers a HUD can show or test (a condition: 0 is no). Their names: hud_value_named.
enum class HudValue : u8 {
    Speed, SpeedMax, Rpm, RedLine, RpmMax, Revs, Gear, SuggestedGear, Throttle, Brake, Clutch, Steering, SideForce, Boost, Fuel, Nitrous,
    Place, Cars, Lap, Laps,
    // yes or no
    Turbo, HasNitrous, HasFuel, HasTires, HasClutch, ShiftLamp, Asm, AsmActive, BrakeSign, OilSign, Headlamp, Driver, Chase, Touch, Mph, Online, LongRace, Leader,
    Count
};
using HudValues = std::array<float, size_t(HudValue::Count)>;
std::optional<HudValue> hud_value_named(std::string_view name);

// The words of a text's {braces}.
enum class HudWord : u8 {
    Speed, SpeedUnit, Rpm, Gear, SuggestedGear, Place, Cars, Lap, Laps, LapTime, BestTime, LastTime, TotalTime, Odometer, Fuel, Boost,
    GapLeader, GapAhead, GapBehind, NameAhead, NameBehind, Count
};
std::optional<HudWord> hud_word_named(std::string_view name);

// A value of the race's, or a number.
struct HudNumber {
    float number = 0;
    std::optional<HudValue> value;
    float of(const HudValues& v) const { return value ? v[size_t(*value)] : number; }
};

struct HudColor {
    u8 r = 255, g = 255, b = 255, a = 255;
    bool operator==(const HudColor&) const = default;
};
std::optional<HudColor> parse_hud_color(std::string_view s); // "#RRGGBB" or "#RRGGBBAA", the # as liked

struct HudTest { // one of a `when`'s: all of them have to hold
    enum class Is : u8 { Yes, No, Less, More, AtMost, AtLeast, Equal } is = Is::Yes;
    HudNumber a, b;
};

struct HudPart {
    enum class Kind : u8 { Box, Picture, Text, Bar, Needle, Arc, Scale, Map, Tires, Leaderboard } kind = Kind::Box;
    enum class Side : u8 { Left, Middle, Right } side = Side::Middle; // the side of the screen it keeps to
    enum class Edge : u8 { Auto, Top, Middle, Bottom } edge = Edge::Auto; // (on a picture narrower than 4:3)
    // The option of the game's that switches it off with the disc's own (race_display_position ...).
    enum class Option : u8 { None, Position, Lap, Time, Meter, Map } option = Option::None;
    enum class Align : u8 { Left, Center, Right } align = Align::Left;
    enum class Toward : u8 { Right, Left, Up, Down } toward = Toward::Right;

    std::string name; // its section's words, for messages
    std::vector<HudTest> when;
    bool blink = false;
    float x = 0, y = 0, w = 0, h = 0;
    std::optional<float> y_under_mirror; // its y in the driver's views and with touch controls (their top row)
    HudColor color, back{0, 0, 0, 0}, red{232, 0, 18, 255};
    std::optional<HudColor> color_to; // a bar's color at its full end
    std::string picture;              // its path from the HUD's folder
    HudNumber value, min, max{1, {}};
    std::optional<HudNumber> red_from;
    // text
    std::string font = "text";
    float size = 100, shadow = 0; // percent; frame pixels
    struct Piece {
        std::string words;
        std::optional<HudWord> word;
    };
    std::vector<Piece> text;
    // bar
    int segments = 0;
    float gap = 1;
    // needle, arc, scale: degrees clockwise from straight up
    float from = -135, to = 135, radius = 50, thickness = 3, length = 50, tail = 8, width = 4, pivot_x = 0, pivot_y = 0;
    HudNumber step{1, {}};
    float divide = 1, tick = 5, inset = 12;
    // leaderboard
    int rows = 8;
    float row_height = 18;
    HudColor text_color{255, 255, 255, 255}, own_color{240, 242, 245, 242}, own_text{0, 0, 0, 255};

    bool shown(const HudValues& v) const;
};

struct HudLayout {
    std::string name, author, description;
    std::vector<HudPart> parts; // in the order drawn
};

// The file's text as a layout. What cannot be read of it is left out with a line in `warnings`; no layout (and `error`) when nothing
// of it can be drawn.
std::optional<HudLayout> parse_hud(std::string_view ini, std::vector<std::string>& warnings, std::string& error);

// How far `v` is from `min` to `max`, 0 .. 1 (a range of nothing: 0).
float hud_share(float v, float min, float max);
// The marks of a scale: its values from `min` to `max`, at most 100 (a step too small for it: none).
std::vector<float> hud_marks(float min, float max, float step);

// A leaderboard's places (from 1) when `cars` do not all fit its `rows`: the first three and those around `me`, or with few rows
// only those around `me`.
std::vector<int> hud_board(int cars, int me, int rows);

// A HUD of a mod.
struct ModHud {
    std::string id;     // "<mod>/<name>", as config.ini keeps it
    std::string mod;    // the mod's folder
    std::string folder; // its pictures' (a host path)
    std::string error;  // empty: loaded
    std::vector<std::string> warnings;
    HudLayout layout;
    bool active = true; // its mod is on
    bool loaded() const { return error.empty(); }
    bool usable() const { return active && loaded(); }
};
// The largest picture a HUD may have (pixels a side), all of them together (pixels), and the longest file.
inline constexpr u32 kHudPictureSide = 2048;
inline constexpr u64 kHudPicturePixels = 16u << 20;
inline constexpr size_t kHudFileSize = 256 << 10, kHudParts = 400;

// A mod's HUDs, its folder `root`.
std::vector<ModHud> read_mod_huds(const std::string& mod, const std::string& root);
std::vector<ModHud> all_mod_huds(std::span<const gt3r::ModInfo> mods); // (the mods that are off too: ModHud::active)
const ModHud* find_hud(std::span<const ModHud> huds, std::string_view id); // (a usable one)

} // namespace gt4r::race
