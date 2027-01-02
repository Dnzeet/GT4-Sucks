#include "gt4r/race/mod_hud.h"

#include "base/config.h"
#include "base/file.h"
#include "formats/png_reader.h"
#include "vfs/vfs.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <set>

namespace gt4r::race {

namespace {

using Option = HudPart::Option;
using Kind = HudPart::Kind;

struct ValueName {
    const char* name;
    HudValue value;
    Option option;
};
constexpr ValueName kValues[] = {
    {"speed", HudValue::Speed, Option::Meter}, {"speed_max", HudValue::SpeedMax, Option::Meter}, {"rpm", HudValue::Rpm, Option::Meter},
    {"red_line", HudValue::RedLine, Option::Meter}, {"rpm_max", HudValue::RpmMax, Option::Meter}, {"revs", HudValue::Revs, Option::Meter},
    {"gear", HudValue::Gear, Option::Meter}, {"suggested_gear", HudValue::SuggestedGear, Option::Meter}, {"throttle", HudValue::Throttle, Option::Meter},
    {"brake", HudValue::Brake, Option::Meter}, {"clutch", HudValue::Clutch, Option::Meter}, {"steering", HudValue::Steering, Option::Meter},
    {"side_force", HudValue::SideForce, Option::Meter}, {"boost", HudValue::Boost, Option::Meter}, {"fuel", HudValue::Fuel, Option::Meter},
    {"nitrous", HudValue::Nitrous, Option::Meter}, {"place", HudValue::Place, Option::Position}, {"cars", HudValue::Cars, Option::Position},
    {"lap", HudValue::Lap, Option::Lap}, {"laps", HudValue::Laps, Option::Lap}, {"turbo", HudValue::Turbo, Option::Meter},
    {"has_nitrous", HudValue::HasNitrous, Option::Meter}, {"has_fuel", HudValue::HasFuel, Option::Meter}, {"has_tires", HudValue::HasTires, Option::Meter},
    {"has_clutch", HudValue::HasClutch, Option::Meter}, {"shift_lamp", HudValue::ShiftLamp, Option::Meter}, {"asm", HudValue::Asm, Option::Meter},
    {"asm_active", HudValue::AsmActive, Option::Meter},
    {"brake_sign", HudValue::BrakeSign, Option::Meter}, {"oil_sign", HudValue::OilSign, Option::Meter}, {"headlamp", HudValue::Headlamp, Option::Meter}, {"driver", HudValue::Driver, Option::None},
    {"chase", HudValue::Chase, Option::None}, {"touch", HudValue::Touch, Option::None}, {"mph", HudValue::Mph, Option::None},
    {"online", HudValue::Online, Option::None}, {"long_race", HudValue::LongRace, Option::None}, {"leader", HudValue::Leader, Option::None},
};
static_assert(std::size(kValues) == size_t(HudValue::Count));

struct WordName {
    const char* name;
    HudWord word;
    Option option;
};
constexpr WordName kWords[] = {
    {"speed", HudWord::Speed, Option::Meter}, {"speed_unit", HudWord::SpeedUnit, Option::Meter}, {"rpm", HudWord::Rpm, Option::Meter},
    {"gear", HudWord::Gear, Option::Meter}, {"suggested_gear", HudWord::SuggestedGear, Option::Meter}, {"place", HudWord::Place, Option::Position},
    {"cars", HudWord::Cars, Option::Position}, {"lap", HudWord::Lap, Option::Lap}, {"laps", HudWord::Laps, Option::Lap},
    {"lap_time", HudWord::LapTime, Option::Time}, {"best_time", HudWord::BestTime, Option::Time}, {"last_time", HudWord::LastTime, Option::Time},
    {"total_time", HudWord::TotalTime, Option::Time}, {"odometer", HudWord::Odometer, Option::Meter}, {"fuel", HudWord::Fuel, Option::Meter},
    {"boost", HudWord::Boost, Option::Meter}, {"gap_leader", HudWord::GapLeader, Option::Position}, {"gap_ahead", HudWord::GapAhead, Option::Position},
    {"gap_behind", HudWord::GapBehind, Option::Position}, {"name_ahead", HudWord::NameAhead, Option::Position},
    {"name_behind", HudWord::NameBehind, Option::Position},
};
static_assert(std::size(kWords) == size_t(HudWord::Count));

constexpr std::pair<const char*, Kind> kKinds[] = {
    {"box", Kind::Box}, {"picture", Kind::Picture}, {"text", Kind::Text}, {"bar", Kind::Bar}, {"needle", Kind::Needle},
    {"arc", Kind::Arc}, {"scale", Kind::Scale}, {"map", Kind::Map}, {"tires", Kind::Tires}, {"leaderboard", Kind::Leaderboard},
};
constexpr const char* kFonts[] = {"text", "title", "times", "digits", "big_digits", "meter", "ui"};

std::string clean(std::string_view v) { // a value less its comment ("; ..." after a space; a # is a color's)
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == ';' && (i == 0 || v[i - 1] == ' ' || v[i - 1] == '\t')) {
            v = v.substr(0, i);
            break;
        }
    return std::string(gt3r::trim(v));
}

std::optional<float> number(std::string_view s) {
    s = gt3r::trim(s);
    // (by hand: the C library's follow the system's language, and not every phone's library has from_chars for these)
    bool minus = false;
    if (!s.empty() && (s[0] == '-' || s[0] == '+')) minus = s[0] == '-', s.remove_prefix(1);
    double v = 0, place = 1;
    bool any = false, point = false;
    for (const char c : s) {
        if (c == '.' && !point) {
            point = true;
            continue;
        }
        if (c < '0' || c > '9') return std::nullopt;
        any = true;
        if (point) v += (place /= 10) * (c - '0');
        else v = v * 10 + (c - '0');
        if (v > 1e6) return std::nullopt;
    }
    if (!any) return std::nullopt;
    return float(minus ? -v : v);
}

std::optional<HudNumber> operand(std::string_view s) {
    if (const auto n = number(s)) return HudNumber{*n, {}};
    if (const auto v = hud_value_named(s)) return HudNumber{0, v};
    return std::nullopt;
}

Option option_of(HudValue v) {
    for (const ValueName& n : kValues)
        if (n.value == v) return n.option;
    return Option::None;
}

// "driver, !touch, fuel < 0.25"
bool parse_when(std::string_view s, std::vector<HudTest>& out) {
    using Is = HudTest::Is;
    for (std::string_view one : gt3r::split(s, ',')) {
        one = gt3r::trim(one);
        if (one.empty()) return false;
        HudTest t;
        static constexpr std::pair<const char*, Is> kSigns[] = {{"<=", Is::AtMost}, {">=", Is::AtLeast}, {"<", Is::Less}, {">", Is::More}, {"=", Is::Equal}};
        size_t at = std::string_view::npos;
        std::string_view sign;
        for (const auto& [word, is] : kSigns)
            if (at == std::string_view::npos && (at = one.find(word)) != std::string_view::npos) t.is = is, sign = word;
        if (at != std::string_view::npos) {
            const auto a = operand(one.substr(0, at)), b = operand(one.substr(at + sign.size()));
            if (!a || !b) return false;
            t.a = *a, t.b = *b;
        } else {
            if (one[0] == '!') t.is = Is::No, one.remove_prefix(1);
            const auto v = hud_value_named(one);
            if (!v) return false;
            t.a.value = *v;
        }
        out.push_back(t);
    }
    return true;
}

// "{place} / {cars}": false (and the word) on a word there is not, or a brace left open.
bool parse_text(std::string_view s, std::vector<HudPart::Piece>& out, std::string& bad) {
    std::string plain;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '{') {
            plain += s[i];
            continue;
        }
        const size_t end = s.find('}', i);
        const std::string_view word = end == std::string_view::npos ? s.substr(i) : s.substr(i + 1, end - i - 1);
        const auto w = end == std::string_view::npos ? std::nullopt : hud_word_named(word);
        if (!w) return bad = std::string(word), false;
        if (!plain.empty()) out.push_back({std::exchange(plain, {}), {}});
        out.push_back({{}, w});
        i = end;
    }
    if (!plain.empty()) out.push_back({plain, {}});
    return true;
}

Option deduced_option(const HudPart& p) {
    if (p.kind == Kind::Map) return Option::Map;
    if (p.kind == Kind::Tires) return Option::Meter;
    if (p.kind == Kind::Leaderboard) return Option::Position;
    for (const HudPart::Piece& piece : p.text)
        if (piece.word)
            for (const WordName& n : kWords)
                if (n.word == *piece.word) return n.option;
    if (p.kind == Kind::Scale) return Option::Meter;
    for (const HudNumber* n : {&p.value, &p.max})
        if (n->value) return option_of(*n->value);
    return Option::None;
}

template <class T, size_t N>
bool pick(std::string_view v, const std::pair<const char*, T> (&names)[N], T& out) {
    const std::string word = gt3r::to_lower(v);
    for (const auto& [name, value] : names)
        if (word == name) return out = value, true;
    return false;
}

// One key of a part: false when its value cannot be read; `known` off when the part has no such key.
bool read_key(HudPart& p, const std::string& key, const std::string& v, bool& known) {
    using Side = HudPart::Side;
    using Edge = HudPart::Edge;
    using Align = HudPart::Align;
    using Toward = HudPart::Toward;
    const auto num = [&](float& out, float lo, float hi) {
        const auto n = number(v);
        if (!n || *n < lo || *n > hi) return false;
        return out = *n, true;
    };
    const auto color = [&](HudColor& out) {
        const auto c = parse_hud_color(v);
        return c ? (out = *c, true) : false;
    };
    const auto oper = [&](HudNumber& out) {
        const auto n = operand(v);
        return n ? (out = *n, true) : false;
    };
    const auto whole = [&](int& out, int lo, int hi) {
        float f = 0;
        if (!num(f, float(lo), float(hi)) || f != std::floor(f)) return false;
        return out = int(f), true;
    };
    const Kind k = p.kind;
    const bool round = k == Kind::Needle || k == Kind::Arc || k == Kind::Scale;
    // every part's
    if (key == "x") return num(p.x, -1000, 2000);
    if (key == "y") return num(p.y, -1000, 2000);
    if (key == "y_under_mirror") return p.y_under_mirror.emplace(), num(*p.y_under_mirror, -1000, 2000);
    if (key == "when") return parse_when(v, p.when);
    if (key == "color") return color(p.color);
    if (key == "side") return pick(v, {{"left", Side::Left}, {"middle", Side::Middle}, {"right", Side::Right}}, p.side);
    if (key == "edge") return pick(v, {{"top", Edge::Top}, {"middle", Edge::Middle}, {"bottom", Edge::Bottom}}, p.edge);
    if (key == "option")
        return pick(v, {{"none", Option::None}, {"position", Option::Position}, {"lap", Option::Lap}, {"time", Option::Time}, {"meter", Option::Meter}, {"map", Option::Map}}, p.option);
    if (key == "blink") {
        const std::string w = gt3r::to_lower(v);
        return p.blink = w == "yes", w == "yes" || w == "no";
    }
    if (!round && (key == "w" || key == "h") && !(k == Kind::Leaderboard && key == "h") && !(k == Kind::Text && key == "h")) return num(key == "w" ? p.w : p.h, 0, 2000);
    if ((k == Kind::Picture || k == Kind::Bar || k == Kind::Needle) && key == "picture") return p.picture = v, !v.empty();
    if (k == Kind::Needle && (key == "w" || key == "h")) return num(key == "w" ? p.w : p.h, 0, 2000);
    if (k == Kind::Bar || round) {
        if (key == "min") return oper(p.min);
        if (key == "max") return oper(p.max);
        if (k != Kind::Scale && key == "value") return oper(p.value);
        if (k != Kind::Needle && key == "red_from") return p.red_from.emplace(), oper(*p.red_from);
        if (k != Kind::Needle && key == "red") return color(p.red);
        if (k != Kind::Needle && k != Kind::Scale && key == "back") return color(p.back);
    }
    if (k == Kind::Bar) {
        if (key == "toward") return pick(v, {{"right", Toward::Right}, {"left", Toward::Left}, {"up", Toward::Up}, {"down", Toward::Down}}, p.toward);
        if (key == "segments") return whole(p.segments, 0, 100);
        if (key == "gap") return num(p.gap, 0, 100);
        if (key == "color_to") return p.color_to.emplace(), color(*p.color_to);
    }
    if (round) {
        if (key == "from") return num(p.from, -720, 720);
        if (key == "to") return num(p.to, -720, 720);
        if (k != Kind::Needle && key == "radius") return num(p.radius, 1, 1000);
        if (k == Kind::Arc && key == "thickness") return num(p.thickness, 0.25f, 1000);
        if (k == Kind::Needle) {
            if (key == "length") return num(p.length, 0, 1000);
            if (key == "tail") return num(p.tail, 0, 1000);
            if (key == "width") return num(p.width, 0.25f, 1000);
            if (key == "pivot_x") return num(p.pivot_x, -2000, 2000);
            if (key == "pivot_y") return num(p.pivot_y, -2000, 2000);
        }
        if (k == Kind::Scale) {
            if (key == "step") return oper(p.step);
            if (key == "divide") return num(p.divide, 0.001f, 1e6f);
            if (key == "tick") return num(p.tick, 0, 1000);
            if (key == "inset") return num(p.inset, 0, 1000);
        }
    }
    if (k == Kind::Text || k == Kind::Scale || k == Kind::Leaderboard) {
        if (key == "font") {
            p.font = gt3r::to_lower(v);
            return std::find(std::begin(kFonts), std::end(kFonts), p.font) != std::end(kFonts);
        }
        if (key == "size") return num(p.size, 5, 500);
    }
    if (k == Kind::Text) {
        if (key == "align") return pick(v, {{"left", Align::Left}, {"center", Align::Center}, {"right", Align::Right}}, p.align);
        if (key == "shadow") return num(p.shadow, 0, 10);
    }
    if (k == Kind::Leaderboard) {
        if (key == "rows") return whole(p.rows, 1, 32);
        if (key == "row_height") return num(p.row_height, 6, 100);
        if (key == "text_color") return color(p.text_color);
        if (key == "own_color") return color(p.own_color);
        if (key == "own_text") return color(p.own_text);
    }
    known = false;
    return true;
}

} // namespace

std::optional<HudValue> hud_value_named(std::string_view name) {
    const std::string word = gt3r::to_lower(gt3r::trim(name));
    for (const ValueName& n : kValues)
        if (word == n.name) return n.value;
    return std::nullopt;
}

std::optional<HudWord> hud_word_named(std::string_view name) {
    const std::string word = gt3r::to_lower(gt3r::trim(name));
    for (const WordName& n : kWords)
        if (word == n.name) return n.word;
    return std::nullopt;
}

std::optional<HudColor> parse_hud_color(std::string_view s) {
    s = gt3r::trim(s);
    if (!s.empty() && s[0] == '#') s.remove_prefix(1);
    if (s.size() != 6 && s.size() != 8) return std::nullopt;
    u32 v = 0;
    const auto [end, bad] = std::from_chars(s.data(), s.data() + s.size(), v, 16);
    if (bad != std::errc() || end != s.data() + s.size()) return std::nullopt;
    if (s.size() == 6) v = v << 8 | 0xFF;
    return HudColor{u8(v >> 24), u8(v >> 16), u8(v >> 8), u8(v)};
}

bool HudPart::shown(const HudValues& v) const {
    using Is = HudTest::Is;
    for (const HudTest& t : when) {
        const float a = t.a.of(v), b = t.b.of(v);
        const bool holds = t.is == Is::Yes     ? a != 0
                           : t.is == Is::No    ? a == 0
                           : t.is == Is::Less  ? a < b
                           : t.is == Is::More  ? a > b
                           : t.is == Is::AtMost ? a <= b
                           : t.is == Is::AtLeast ? a >= b
                                                 : std::fabs(a - b) < 1e-4f;
        if (!holds) return false;
    }
    return true;
}

float hud_share(float v, float min, float max) {
    const float share = (v - min) / (max - min);
    return std::isfinite(share) ? std::clamp(share, 0.0f, 1.0f) : 0.0f;
}

std::vector<float> hud_marks(float min, float max, float step) {
    std::vector<float> out;
    if (!(step > 0) || !(max > min) || (max - min) / step > 100) return out;
    const int n = int((max - min) / step + 1e-3f);
    for (int i = 0; i <= n; ++i) out.push_back(min + step * float(i));
    return out;
}

std::vector<int> hud_board(int cars, int me, int rows) {
    std::vector<int> out;
    const int first = cars <= rows ? cars : rows >= 6 ? 3 : 0;
    for (int i = 1; i <= first; ++i) out.push_back(i);
    const int around = std::min(rows - first, cars - first);
    if (around <= 0) return out;
    const int from = std::clamp(me - around / 2, first + 1, cars - around + 1);
    for (int i = 0; i < around; ++i) out.push_back(from + i);
    return out;
}

std::optional<HudLayout> parse_hud(std::string_view text, std::vector<std::string>& warnings, std::string& error) {
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3); // (a byte order mark)
    const gt3r::IniDocument ini = gt3r::IniDocument::parse(text);
    HudLayout hud;
    const auto warn = [&](const std::string& line) {
        if (warnings.size() < 50) warnings.push_back(line);
    };
    for (const gt3r::IniDocument::Section& s : ini.sections()) {
        if (s.name.empty()) {
            if (!s.entries.empty()) warn("lines before the first [section] are not read");
            continue;
        }
        const std::string at = "[" + s.name + "]";
        const std::string lower = gt3r::to_lower(s.name);
        if (lower == "hud") {
            for (const auto& [key, value] : s.entries) {
                if (key == "name") hud.name = clean(value);
                else if (key == "author") hud.author = clean(value);
                else if (key == "description") hud.description = clean(value);
                else warn(at + " has no " + key);
            }
            continue;
        }
        HudPart p;
        if (!pick(std::string_view(lower).substr(0, lower.find(' ')), kKinds, p.kind)) {
            warn(at + " is no part of a HUD");
            continue;
        }
        if (hud.parts.size() >= kHudParts) {
            warn("more than " + std::to_string(kHudParts) + " parts: the rest are left out");
            break;
        }
        p.name = s.name;
        std::set<std::string> seen;
        bool option_given = false, value_given = false, text_given = false, whole = true;
        for (const auto& [key, raw] : s.entries) {
            const std::string value = clean(raw);
            if (!seen.insert(key).second) {
                warn(at + " has " + key + " twice (two parts need two names)");
                continue;
            }
            if (p.kind == Kind::Text && key == "text") {
                std::string bad;
                text_given = true;
                if (!parse_text(value, p.text, bad)) warn(at + ": there is no word '" + bad + "'"), whole = false;
                continue;
            }
            bool known = true;
            const HudPart was = p;
            if (!read_key(p, key, value, known)) {
                warn(at + ": " + key + " = " + value + " cannot be read");
                p = was;
                if (key == "when" || key == "value") whole = false; // (shown at the wrong time, or nothing to show)
                continue;
            }
            if (!known) warn(at + " has no " + key);
            option_given |= key == "option", value_given |= key == "value";
        }
        const auto needs = [&](bool has, const char* what) {
            if (!has && whole) warn(at + " needs " + what), whole = false;
        };
        const bool sized = p.w > 0 && p.h > 0;
        if (p.kind == Kind::Box || p.kind == Kind::Bar || p.kind == Kind::Map || p.kind == Kind::Tires) needs(sized, "w and h");
        if (p.kind == Kind::Leaderboard) needs(p.w > 0, "w");
        if (p.kind == Kind::Picture) needs(!p.picture.empty(), "picture");
        if (p.kind == Kind::Text) needs(text_given, "text");
        if (p.kind == Kind::Bar || p.kind == Kind::Needle) needs(value_given, "value");
        if (p.kind == Kind::Arc && !value_given) p.value = p.max; // (the whole arc)
        if (!whole) continue;
        if (!option_given) p.option = deduced_option(p);
        hud.parts.push_back(std::move(p));
    }
    if (hud.parts.empty()) {
        error = warnings.empty() ? "it has no parts to draw" : "nothing of it can be drawn: " + warnings.front();
        return std::nullopt;
    }
    return hud;
}

std::vector<ModHud> read_mod_huds(const std::string& mod, const std::string& root) {
    std::vector<ModHud> out;
    const std::string huds = root + "/huds";
    for (const std::string& name : gt3r::list_host_dir(huds)) {
        ModHud hud;
        hud.mod = mod;
        std::string file, stem = name;
        if (name.size() > 4 && gt3r::to_lower(std::string_view(name).substr(name.size() - 4)) == ".ini") {
            stem.resize(name.size() - 4);
            hud.folder = huds, file = huds + "/" + name;
        } else if (gt3r::host_path_exists(huds + "/" + name + "/hud.ini")) {
            hud.folder = huds + "/" + name, file = hud.folder + "/hud.ini";
        } else {
            continue;
        }
        hud.id = mod + "/" + stem;
        hud.layout.name = stem;
        const std::optional<Bytes> bytes = gt3r::read_host_file(file);
        if (!bytes) hud.error = "it cannot be read";
        else if (bytes->size() > kHudFileSize) hud.error = "its file is over " + std::to_string(kHudFileSize >> 10) + " KB";
        else if (auto layout = parse_hud({reinterpret_cast<const char*>(bytes->data()), bytes->size()}, hud.warnings, hud.error)) {
            hud.layout = std::move(*layout);
            if (hud.layout.name.empty()) hud.layout.name = stem;
        }
        // Its pictures: those that are missing or too large leave their parts out.
        std::map<std::string, std::string> looked; // (what is wrong with each; empty: nothing)
        u64 pixels = 0;
        std::erase_if(hud.layout.parts, [&](const HudPart& p) {
            if (p.picture.empty()) return false;
            const auto [it, first] = looked.try_emplace(p.picture);
            if (first) {
                std::string& wrong = it->second;
                try {
                    const std::optional<Bytes> png = gt3r::read_mod_folder_file(hud.folder, p.picture);
                    const auto size = png ? gt3r::png_size(*png) : std::nullopt;
                    if (!png) wrong = "is not there";
                    else if (!size) wrong = "is no PNG";
                    else if (size->first > kHudPictureSide || size->second > kHudPictureSide) wrong = "is over " + std::to_string(kHudPictureSide) + " pixels a side";
                    else if (pixels + u64(size->first) * size->second > kHudPicturePixels) wrong = "is more than a HUD's pictures may hold together";
                    else pixels += u64(size->first) * size->second;
                } catch (const std::exception&) {
                    wrong = "is not in the HUD's folder";
                }
            }
            if (it->second.empty()) return false;
            hud.warnings.push_back("[" + p.name + "]: " + p.picture + " " + it->second);
            return true;
        });
        if (hud.error.empty() && hud.layout.parts.empty()) hud.error = "nothing of it can be drawn" + (hud.warnings.empty() ? std::string() : ": " + hud.warnings.front());
        out.push_back(std::move(hud));
    }
    return out;
}

std::vector<ModHud> all_mod_huds(std::span<const gt3r::ModInfo> mods) {
    std::vector<ModHud> out;
    for (const gt3r::ModInfo& m : mods)
        for (ModHud& h : read_mod_huds(m.id, m.root)) h.active = m.active(), out.push_back(std::move(h));
    return out;
}

const ModHud* find_hud(std::span<const ModHud> huds, std::string_view id) {
    for (const ModHud& h : huds)
        if (h.id == id && h.usable()) return &h;
    return nullptr;
}

} // namespace gt4r::race
