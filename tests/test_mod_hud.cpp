// Mod HUDs (race/mod_hud.h): the layout file, its conditions, what is wrong with one, and the example in docs/examples.

#include "gt4r/race/mod_hud.h"
#include "test_framework.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>

#define CHECK_EQ(a, b) CHECK((a) == (b))

using namespace gt4r;
using namespace gt4r::race;

namespace {

HudValues with(std::initializer_list<std::pair<HudValue, float>> set) {
    HudValues v{};
    for (const auto& [at, value] : set) v[size_t(at)] = value;
    return v;
}
std::optional<HudLayout> read(const char* text, std::vector<std::string>& warnings) {
    std::string error;
    return parse_hud(text, warnings, error);
}
struct Folder {
    std::filesystem::path root = std::filesystem::temp_directory_path() / ("gt4r-hud-test-" + std::to_string(std::hash<std::string>{}(__FILE__)));
    Folder() { std::filesystem::remove_all(root), std::filesystem::create_directories(root / "huds" / "two"); }
    ~Folder() { std::filesystem::remove_all(root); }
    void write(const char* path, const std::string& text) const { std::ofstream(root / path, std::ios::binary) << text; }
};

} // namespace

TEST(mod_hud_layout) {
    std::vector<std::string> warnings;
    const auto hud = read("\xEF\xBB\xBF[hud]\n"
                          "name = Night Shift ; its name\n"
                          "[text speed]\n"
                          "x = 320.5\ny = 440\ntext = {speed} {speed_unit}\nfont = big_digits\nalign = right\ncolor = #FF8000 ; orange\nside = right\n"
                          "[bar fuel]\n"
                          "x = 10\ny = 20\nw = 60\nh = 5\nvalue = fuel\nred_from = 0.5\ntoward = up\nwhen = has_fuel, fuel < 0.25, !driver\n"
                          "[needle revs]\n"
                          "x = 500\ny = 400\nvalue = rpm\nmin = 0\nmax = rpm_max\nfrom = -120\nto = 120\n"
                          "[map]\nw = 100\nh = 80\n"
                          "[box behind]\nw = 5\nh = 5\ncolor = 00000080\noption = time\n",
                          warnings);
    CHECK(hud && warnings.empty());
    if (!hud) return;
    CHECK_EQ(hud->name, std::string("Night Shift"));
    CHECK_EQ(hud->parts.size(), size_t(5));
    const HudPart& speed = hud->parts[0];
    CHECK(speed.kind == HudPart::Kind::Text && speed.align == HudPart::Align::Right && speed.side == HudPart::Side::Right);
    CHECK(speed.x == 320.5f && (speed.color == HudColor{255, 128, 0, 255}));
    CHECK_EQ(speed.text.size(), size_t(3));
    CHECK(speed.text[0].word == HudWord::Speed && speed.text[1].words == " " && speed.text[2].word == HudWord::SpeedUnit);
    // (the game's own options switch off what they switch off of the disc's display)
    CHECK(speed.option == HudPart::Option::Meter && hud->parts[3].option == HudPart::Option::Map && hud->parts[4].option == HudPart::Option::Time);
    CHECK(hud->parts[4].color.a == 128);
    const HudPart& fuel = hud->parts[1];
    CHECK(fuel.shown(with({{HudValue::HasFuel, 1}, {HudValue::Fuel, 0.2f}})));
    CHECK(!fuel.shown(with({{HudValue::HasFuel, 1}, {HudValue::Fuel, 0.25f}})));
    CHECK(!fuel.shown(with({{HudValue::HasFuel, 1}, {HudValue::Fuel, 0.2f}, {HudValue::Driver, 1}})));
    CHECK(!fuel.shown(with({{HudValue::Fuel, 0.2f}})));
    const HudPart& revs = hud->parts[2];
    CHECK(revs.max.of(with({{HudValue::RpmMax, 9000}})) == 9000 && revs.from == -120 && revs.to == 120);
}

// What cannot be read is told and left out, the rest is drawn.
TEST(mod_hud_mistakes) {
    std::vector<std::string> warnings;
    const auto hud = read("[text a]\ntext = {sped}\n"        // no such word
                          "[text b]\ntext = {speed\n"         // a brace left open
                          "[bar c]\nw = 5\nh = 5\n"           // no value
                          "[bar d]\nw = 5\nh = 5\nvalue = x\n" // no such value
                          "[box e]\nw = 5\nh = 5\nwhen = turbo, nothing\n"
                          "[gauge f]\nw = 5\n"                // no such part
                          "[box g]\nx = nan\ny = 1e9\nw = 5\nh = 5\ncolour = red\ncolor = red\n",
                          warnings);
    CHECK(hud && hud->parts.size() == 1 && hud->parts[0].name == "box g");
    CHECK(hud && hud->parts[0].x == 0 && hud->parts[0].y == 0 && (hud->parts[0].color == HudColor{}));
    CHECK_EQ(warnings.size(), size_t(10));
    std::string error;
    warnings.clear();
    CHECK(!parse_hud("", warnings, error) && !error.empty());
    // Two parts of one name are one section: told, not mixed up in silence.
    warnings.clear();
    CHECK(read("[box]\nw = 5\nh = 5\n[box]\nw = 6\nh = 6\n", warnings) && warnings.size() == 2);
}

TEST(mod_hud_numbers) {
    CHECK(hud_share(5, 0, 10) == 0.5f && hud_share(-5, 0, 10) == 0 && hud_share(50, 0, 10) == 1);
    CHECK(hud_share(5, 3, 3) == 0 || hud_share(5, 3, 3) == 1); // (never something that is no number)
    CHECK(hud_share(0, 0, 0) == 0 && hud_share(std::numeric_limits<float>::quiet_NaN(), 0, 1) == 0);
    CHECK(hud_share(2, 10, 0) == 0.8f); // (a range the other way round)
    CHECK_EQ(hud_marks(0, 9000, 1000).size(), size_t(10));
    CHECK(hud_marks(0, 9000, 1).empty() && hud_marks(0, 9000, 0).empty() && hud_marks(5, 0, 1).empty());
    CHECK(hud_board(6, 5, 8) == (std::vector<int>{1, 2, 3, 4, 5, 6}));
    CHECK(hud_board(32, 20, 8) == (std::vector<int>{1, 2, 3, 18, 19, 20, 21, 22}));
    CHECK(hud_board(32, 1, 8) == (std::vector<int>{1, 2, 3, 4, 5, 6, 7, 8}));
    CHECK(hud_board(32, 32, 7) == (std::vector<int>{1, 2, 3, 29, 30, 31, 32}));
    CHECK(hud_board(32, 20, 3) == (std::vector<int>{19, 20, 21}));
    CHECK(hud_board(32, 32, 1) == (std::vector<int>{32}));
    CHECK(!parse_hud_color("#12345") && !parse_hud_color("#12345G") && !parse_hud_color(""));
}

TEST(mod_hud_folder) {
    const Folder f;
    f.write("huds/One.ini", "[box a]\nw = 5\nh = 5\n");
    f.write("huds/two/hud.ini", "[hud]\nname = Second\n[box a]\nw = 5\nh = 5\n[picture b]\npicture = gone.png\n[picture c]\npicture = ../One.ini\n[picture d]\npicture = bad.png\n");
    f.write("huds/two/bad.png", "no picture");
    f.write("huds/three.ini", "[picture b]\npicture = gone.png\n");
    f.write("huds/notes.txt", "not a HUD");
    const std::vector<ModHud> huds = read_mod_huds("my-mod", f.root.string());
    CHECK_EQ(huds.size(), size_t(3));
    const ModHud* one = find_hud(huds, "my-mod/One");
    CHECK(one && one->layout.name == "One" && one->warnings.empty());
    const ModHud* two = find_hud(huds, "my-mod/two");
    CHECK(two && two->layout.name == "Second" && two->layout.parts.size() == 1 && two->warnings.size() == 3);
    CHECK(!find_hud(huds, "my-mod/three")); // (nothing of it can be drawn)
    CHECK(read_mod_huds("none", (f.root / "none").string()).empty());
}

// The guide's example loads whole.
TEST(mod_hud_example) {
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path() / "docs/examples/club-racer-hud";
    if (!std::filesystem::exists(root)) SKIP("no source folder");
    const std::vector<ModHud> huds = read_mod_huds("club-racer-hud", root.string());
    CHECK_EQ(huds.size(), size_t(1));
    for (const ModHud& h : huds) {
        CHECK(h.loaded());
        for (const std::string& w : h.warnings) std::printf("%s\n", w.c_str());
        CHECK(h.warnings.empty());
    }
}
