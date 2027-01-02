#include "gt4r/app/picture_shape.h"
#include "gt4r/app/race_hud.h"
#include "gt4r/app/race_hud_gt7sucks_assets.h"
#include "gt4r/app/race_hud_gt7sucks_font.h"
#include "gt4r/app/race_hybrid_monitor.h"
#include "formats/pcsx2_textures.h"
#include "gt4r/app/kanji_cells.h"
#include "gt4r/menu/kanji_font.h"
#include "gt4r/app/game_area.h"
#include "gt4r/app/touch_clear.h"
#include "gt4r/menu/text_layout.h"

#include "base/log.h"
#include "disc/core_image.h"
#include "formats/png_reader.h"
#include "formats/gs_memory.h"
#include "formats/text/text_layout.h"
#include "vfs/vfs.h"
#include "gt4r/menu/font.h"
#include "gt4r/menu/image_pack.h"
#include "gt4r/menu/text_table.h"

#include <optional>

#include <algorithm>
#include <cmath>
#include <array>
#include <map>
#include <memory>
#include <tuple>

namespace gt4r {

namespace {

using race::DisplayPlace;
using race::DisplayRect;
using race::Rgba8;
namespace element = race::element;

constexpr float kPi = 3.14159265f;
// The display's canvas is 640 x 480 (y down); on a wide picture it runs from x = -106.667 to
// 746.667, and the whole is drawn at one scale so that everything keeps its shape. On a picture
// narrower than 4:3 it fits the width, in the middle, and the parts at the top and the bottom move
// out to the picture's edges (EdgeScope). (game_area.h.)
float scale() { return game_area::scale(); }

constexpr u32 kTextGray = 0x80C8C8C8u, kMeterBlue = 0x80E3B896u, kNeutral = 0x80808080u, kRefuelTint = 0x805EA8F2u;
constexpr float kMessageShadow = 1.2f; // RaceMessageDisplay (0x3A4C20), in frame pixels

// Where the canvas' own (0, 0) lies on it: moved while a two-player half's display is drawn.
SDL_FPoint origin{0, 0};
// Ours: how far the parts drawn now move down (canvas units): on a picture narrower than 4:3 the top's up and the bottom's down by
// what the canvas has above and below it, to the picture's edges.
float edge_y = 0;
// Ours, touch screens: a group of parts drawn smaller about a corner of theirs (canvas units), as GroupScale sets it.
struct Shrink {
    float k = 1, px = 0, py = 0, dy = 0; // (dy: then moved down so far)
};
Shrink shrink;
SDL_FRect to_ui(const DisplayRect& r) {
    const float k = scale(), g = shrink.k;
    const float x = shrink.px + (r.x - shrink.px) * g, y = shrink.py + (r.y - shrink.py) * g + shrink.dy;
    return {(x + origin.x + game_area::side()) * k, (y + origin.y + edge_y + game_area::top()) * k, r.w * g * k, r.h * g * k};
}
SDL_FPoint to_ui(float x, float y) {
    const float k = scale(), g = shrink.k;
    x = shrink.px + (x - shrink.px) * g, y = shrink.py + (y - shrink.py) * g + shrink.dy;
    return {(x + origin.x + game_area::side()) * k, (y + origin.y + edge_y + game_area::top()) * k};
}
struct OriginScope {
    explicit OriginScope(SDL_FPoint at) { origin = at; }
    ~OriginScope() { origin = {0, 0}; }
};
struct GroupScale {
    explicit GroupScale(const Shrink& to) : was(shrink) { shrink = to; }
    ~GroupScale() { shrink = was; }
    Shrink was;
};
// The parts of the top (`dir` -1) or the bottom (1) of the display while it lasts.
struct EdgeScope {
    explicit EdgeScope(float dir) : was(edge_y) { edge_y = dir * game_area::top(); }
    ~EdgeScope() { edge_y = was; }
    float was;
};

struct TouchShiftScope { // (the moves are the race display's only: the pages drawn after it keep the program's places)
    TouchShiftScope(float right, float left) { race::set_touch_shift(right, left); }
    ~TouchShiftScope() { race::set_touch_shift(0, 0); }
};

// A text color: the GS color's RGB as it is, its alpha with 0x80 as opaque.
Rgba8 text_color(u32 c, float opacity) {
    Rgba8 o;
    o.r = u8(c), o.g = u8(c >> 8), o.b = u8(c >> 16);
    o.a = u8(std::clamp(float(std::min(255u, (c >> 24) * 255u / 128u)) * opacity, 0.0f, 255.0f));
    return o;
}

// Pen flags of the game's text draw.
constexpr int kEndsAtPen = 2, kCentered = 3, kMiddleOfLine = 12;
// The element aligns the line itself and draws it from its left edge (race_hud's draw_text).
constexpr int kPlain = 0x100;

// The frame the display's texts are placed on now (its projection): a half's while it is drawn, else the one-view display's.
std::optional<race::DisplayFrame> text_frame;
struct TextFrameScope {
    explicit TextFrameScope(const race::DisplayFrame& f) : was(text_frame) { text_frame = f; }
    ~TextFrameScope() { text_frame = was; }
    std::optional<race::DisplayFrame> was;
};

} // namespace

// A glyph's place in a font's disc picture (`src`) moved to the picture drawn (menu::shown_atlas).
static void scale_to_atlas(SDL_FRect& src, const gt3r::text::LatinFont& font, int variant) {
    const auto k = menu::atlas_scale(font, variant);
    src = {src.x * k[0], src.y * k[1], src.w * k[0], src.h * k[1]};
}

struct RaceHud::Impl {
    struct Picture {
        SDL_Texture* texture = nullptr;
        float w = 0, h = 0;
    };
    SDL_Renderer* r = nullptr;
    gt3r::Vfs* vfs = nullptr;
    gt3r::text::FontFile fonts;
    std::map<std::string, const gt3r::text::LatinFont*> font_by_name;
    std::map<std::pair<const gt3r::text::LatinFont*, int>, SDL_Texture*> atlases;
    std::map<std::string, menu::FontSpacing> spacing; // the fonts' GT4 spacing (FT01 +0x14, +0x15) by name
    gt3r::text::FontFile menu_fonts; // the movies' (font/menu.fnt)
    gt3r::text::FontFile race_fonts; // the movies' on Prologue's disc (font/race.fnt: FC_16 .. FC_48, DC_12)
    // Prologue's disc: its movies' fonts and their wide-picture rule. (Every Gran Turismo 4 disc carries font/race.fnt and
    // Prologue's movies too, which its program does not use: the disc decides, not the files.)
    bool prologue = false;
    std::map<std::pair<const race::StrobeMovie*, size_t>, SDL_Texture*> movie_textures;
    std::map<std::pair<const race::StrobeMovie*, size_t>, SDL_Texture*> gradient_textures; // (a gradient's ramp, 256 x 1)
    Bytes pack_file;
    std::optional<menu::ImagePack> pack;
    std::map<std::string, Picture> pictures;
    Picture course_logo;
    race::DisplayLayout layout, total, mode1, split[2]; // (the halves': above and below, side by side)
    const race::DisplayLayout* cur = &layout; // the layout drawn now
    std::array<menu::TextColor, 4> button_colors{};
    std::vector<race::DialFace> rev_faces, speed_faces, speed_faces_by[2]; // the speedometer's: now, km/h, mph
    race::CourseMap map;
    SDL_Texture* map_texture = nullptr;
    std::optional<menu::TextTable> words;
    std::string language; // the pack's
    // The region's double-byte font (0x108D80's race choice: Korea's kr_race.kf) and its cells; none on US and European discs.
    std::optional<menu::KanjiFont> kanji;
    std::unique_ptr<KanjiCells> kanji_cells;
    // The face for a Latin font's double-byte characters: the one nearest its cell height.
    const menu::KanjiFace* kanji_face(const gt3r::text::LatinFont* f) const { return kanji && f ? kanji->face_for_height(f->kanji_height) : nullptr; }
    // A double-byte glyph's cell (PlacedGlyph without a font) in the face's palette for `variant`; null when there is none.
    SDL_Texture* kanji_cell(const menu::TextStyle& st, int variant, const menu::PlacedGlyph& g, SDL_FRect& src) {
        if (!st.kanji || !kanji || !kanji_cells) return nullptr;
        return kanji_cells->cell(*kanji, *st.kanji, variant, g.code, src);
    }
    bool mph = false;
    float needle_from[3] = {0, 0, 0}; // the dials' needles last frame (speed, revs, boost), for their trail
    bool needle_set = false;
    float sign_levels[2][3] = {}; // the signs' last levels (by half)
    // The suggested gear's and the shift lamp's blinkers (by half), the suggested gear's fade (in and out in 0.2 s) and
    // the gear it last showed, and each part's last time.
    race::Blinker gear_blinkers[2] = {race::suggested_gear_blinker(), race::suggested_gear_blinker()};
    race::Blinker lamp_blinkers[2] = {race::shift_lamp_blinker(), race::shift_lamp_blinker()};
    race::Blinker wrong_way_blinkers[2] = {race::wrong_way_blinker(), race::wrong_way_blinker()};
    // The hybrid panel's monitor (its picture relit each frame), its last time, and the stability lamp's blinker.
    HybridMonitor monitor;
    Picture monitor_picture;
    bool monitor_read = false;
    double monitor_time = 0, hybrid_lamp_time = 0;
    race::Blinker hybrid_lamp = race::hybrid_lamp_blinker();
    float gear_fade[2] = {};
    int gear_shown[2] = {};
    double gear_time[2] = {}, lamp_time[2] = {}, wrong_way_time[2] = {};
    // GT7 Sucks overtake / overtaken indicator state.
    int ot_last_place = 0, ot_last_field = 0, ot_delta = 0, ot_new_place = 1;
    double ot_last_time = -1.0, ot_banner_end = -1.0;
    std::string ot_rival;
    // Seconds since a part's last frame (none when the race's clock went back or stood still, at most 0.1).
    static float since(double now, double& last) { return float(std::clamp(now - std::exchange(last, now), 0.0, 0.1)); }
    // Touch screens: the chase panel's groups tied to the right and to the left side, drawn smaller where the controls leave them
    // too little room beside the sideways G meter (ours; the shared engine's race display shrinks its meters the same way).
    Shrink lower_shrink[2]; // (0 left, 1 right)

    SDL_Texture* make_texture(const gt3r::Tex1::Image& img) {
        if (!img.width || !img.height) return nullptr;
        SDL_Texture* t = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, int(img.width), int(img.height));
        if (!t) return nullptr;
        SDL_UpdateTexture(t, nullptr, img.rgba.data(), int(img.width * 4));
        shape::mark(t, img);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
        return t;
    }

    // A picture of the pack by its short name ("JP/lap"): the pack's entry image/<name>.png.
    const Picture& picture(const std::string& name) {
        auto it = pictures.find(name);
        if (it != pictures.end()) return it->second;
        Picture p;
        try {
            if (!pack) {
            } else if (const menu::ImagePack::Entry* e = pack->find("image/" + name + ".png")) p = read_picture(pack->read(*e));
            else if (name.starts_with("rev_") || name.starts_with("speed_")) {
                // (A dial's face this language's pack lacks: Japan's disc has them all in JP/ and TW/ alone.)
                if (const std::optional<Bytes> set = race::find_dial_face([this](const std::string& path) { return vfs->read(path); }, name)) p = read_picture(*set);
            }
        } catch (const std::exception& e) {
            LOG_WARN("Race display: picture %s: %s", name.c_str(), e.what());
        }
        return pictures.emplace(name, p).first->second;
    }
    Picture read_picture(ByteSpan set) {
        Picture p;
        const gt3r::Tex1 tex = gt3r::Tex1::parse(set);
        if (tex.textures.empty()) return p;
        gt3r::GsMemory gs;
        tex.upload(set, gs);
        auto replacement = gt3r::texture_pack::pcsx2_ui_picture(tex, gs, 0);
        const gt3r::Tex1::Image img = replacement ? std::move(*replacement) : tex.decode(gs, 0);
        p.texture = make_texture(img);
        p.w = float(img.layout_width()), p.h = float(img.layout_height());
        return p;
    }

    // A picture over a rectangle of the canvas, tinted (0x80 neutral); `part`: the left part of it.
    // `straight`: the tint as the color itself (a picture that is white where drawn, its tint past 0x80).
    void draw_picture(const Picture& p, const DisplayRect& at, u32 tint, float opacity, float part = 1, bool straight = false) {
        if (!p.texture || opacity <= 0 || part <= 0) return;
        Rgba8 c = race::gs_color(tint, opacity);
        if (straight) c.r = u8(tint & 0xFF), c.g = u8((tint >> 8) & 0xFF), c.b = u8((tint >> 16) & 0xFF);
        SDL_SetTextureColorMod(p.texture, c.r, c.g, c.b);
        SDL_SetTextureAlphaMod(p.texture, c.a);
        float w = 0, h = 0;
        SDL_GetTextureSize(p.texture, &w, &h);
        const SDL_FRect src{0, 0, w * part, h};
        const SDL_FRect dst = to_ui({at.x, at.y, at.w * part, at.h});
        const shape::Anchor from_left(part < 1 ? to_ui(at.x, 0).x : std::numeric_limits<float>::quiet_NaN()); // (a part grows from the left)
        shape::render_texture(r, p.texture, &src, &dst);
    }
    // A picture at a place of the layout, at the place's size or its own.
    DisplayRect draw_at(const std::string& name, const DisplayPlace& place, u32 tint, float opacity, float part = 1) {
        const Picture& p = picture(name);
        const DisplayRect at = race::place_rect(place, p.w, p.h, true);
        draw_picture(p, at, tint, opacity, part);
        return at;
    }

    // "FC_26*80,80#1": a font, its scale in percent, its palette (1: the plain glyphs).
    struct FontSpec {
        const gt3r::text::LatinFont* font = nullptr;
        float sx = 1, sy = 1;
        int variant = 0;
    };
    FontSpec font(const char* name, float percent = 100, int variant = 0) {
        FontSpec f;
        const auto it = font_by_name.find(name);
        f.font = it == font_by_name.end() ? nullptr : it->second;
        f.sx = f.sy = percent / 100.0f;
        f.variant = variant;
        return f;
    }
    // A line of the display's text as Gran Turismo 4's text renderer lays it out (0x492978 a character, the pen's whole as its
    // width: 0x490A98, 0x491220), at the origin, its line's top at 0: x in canvas units, y in frame lines.
    menu::TextLayout layout_line(const FontSpec& f, const std::string& s, float squeeze = 1) const {
        menu::TextStyle st;
        st.font = f.font;
        if (const auto it = spacing.find(f.font->name); it != spacing.end()) st.spacing = it->second;
        st.scale_x = f.sx * squeeze, st.scale_y = f.sy;
        st.kanji = kanji_face(f.font);
        st.one_line = true;
        st.align = gt3r::text::HAlign::Left, st.valign = gt3r::text::VAlign::Top;
        return menu::layout_menu_text(s, st, 0, 0);
    }
    float text_width(const FontSpec& f, const std::string& s) const { return f.font ? layout_line(f, s).width : 0; }
    // Text at a pen of the canvas, placed as the program places it (docs/formats/race_display.md "Where a text lands"): the
    // place goes through the display's projection onto the frame (race::text_start, 0x44DCC0 -> 0x44E1E0), the line starts at
    // the place's whole pixel and line, and its glyphs are in frame pixels. `flags`: bits 0-1: 0 it starts at the pen, 2 it ends
    // there, 3 it is centered on it; bits 2-3: 0 the pen is on the baseline, 12 at the middle of the line, 4 the line's top.
    // kPlain: the element puts the line's left edge from the pen by its width itself (0x3AFD18) and draws it from there
    // (0x44E030: the left edge through the projection); otherwise the text renderer aligns it about the pen's pixel (0x44E088).
    // `squeeze`: an x factor on top of the font's. Returns the text's left edge (the element's own, before the projection, for
    // kPlain).
    // `shadow`: drawn first that many frame pixels right and down in black, its alpha (the text's, 0 .. 1) 2a - 0.25 times 4/3
    // within 0 .. 1 (0x44DE80 -> 0x44DEE8), then the glyph (0x4925DC).
    float draw_text(const FontSpec& f, float x, float y, int flags, u32 color, float opacity, const std::string& s, float squeeze = 1,
                    float shadow = 0) {
        if (!f.font || s.empty() || opacity <= 0) return x;
        const menu::TextLayout lay = layout_line(f, s, squeeze);
        const race::DisplayFrame fr = text_frame ? *text_frame : race::single_frame(game_area::side());
        const float across = float(fr.width) / (fr.right - fr.left), down = (fr.bottom - fr.top) / float(fr.height);
        int pen = flags & 15;
        float px = x;
        if (flags & kPlain) {
            if ((flags & 3) == kEndsAtPen) px = x - lay.width;
            else if ((flags & 3) == kCentered) px = x - lay.width * 0.5f;
            pen &= 12;
        }
        const race::TextStart at = race::text_start(fr, px, y + fr.shift_y, pen, lay.width * across, f.font->ascent, f.font->line_height, f.sy);
        const float left = race::frame_to_canvas_x(fr, at.x);
        const Rgba8 c = text_color(color, opacity);
        // (a font drawn narrow for a 16:9 TV widens the line about where it is aligned: picture_shape.h)
        const int how = flags & 3;
        const shape::Anchor anchor(to_ui(left + (how == kEndsAtPen ? lay.width : how == kCentered ? lay.width * 0.5f : 0.0f), 0).x);
        menu::TextStyle kst; // (the layout's double-byte face)
        kst.kanji = kanji_face(f.font);
        for (const menu::PlacedGlyph& g : lay.glyphs) {
            if (!g.sw || !g.sh) continue;
            SDL_FRect src{float(g.sx), float(g.sy), float(g.sw), float(g.sh)};
            SDL_Texture* atlas = nullptr;
            if (!g.font) atlas = kanji_cell(kst, f.variant, g, src);
            else {
                SDL_Texture*& a = atlases[{g.font, f.variant}];
                if (!a) a = make_texture(menu::shown_atlas(*g.font, f.variant));
                atlas = a;
                scale_to_atlas(src, *g.font, f.variant);
            }
            if (!atlas) continue;
            if (shadow > 0) {
                const float a = std::clamp((2.0f * float(c.a) / 255.0f - 0.25f) * (4.0f / 3.0f), 0.0f, 1.0f);
                SDL_SetTextureColorMod(atlas, 0, 0, 0);
                SDL_SetTextureAlphaMod(atlas, u8(a * 255.0f + 0.5f));
                const SDL_FRect under = to_ui({left + g.x + shadow / across, race::frame_to_canvas_y(fr, float(at.top) + g.y + shadow), g.w, g.h * down});
                shape::render_texture(r, atlas, &src, &under);
            }
            SDL_SetTextureColorMod(atlas, c.r, c.g, c.b);
            SDL_SetTextureAlphaMod(atlas, c.a);
            const SDL_FRect dst = to_ui({left + g.x, race::frame_to_canvas_y(fr, float(at.top) + g.y), g.w, g.h * down});
            shape::render_texture(r, atlas, &src, &dst);
        }
        return (flags & kPlain) ? px : left;
    }

    // Untextured triangles on the canvas (the needles, the red zone): colors as they are.
    void triangles(const std::vector<SDL_Vertex>& v) {
        if (v.size() >= 3) SDL_RenderGeometry(r, nullptr, v.data(), int(v.size() / 3 * 3), nullptr, 0);
    }
    static SDL_Vertex vertex(float x, float y, u8 red, u8 green, u8 blue, float alpha) {
        SDL_Vertex v{};
        v.position = to_ui(x, y);
        v.color = {float(red) / 255, float(green) / 255, float(blue) / 255, std::clamp(alpha, 0.0f, 1.0f)};
        return v;
    }

    void draw_top(const HudState& s);
    void draw_words(const HudState& s);
    void draw_refuel(const HudState& s);
    void draw_status(const HudState& s, float sx, float sy);
    void draw_targets(const HudState& s);
    void draw_tires(const HudState& s, const DisplayPlace& place);
    void draw_map(const HudState& s, const DisplayRect* box = nullptr); // (`box`: fitted into it, in place of the disc's place)
    // The chase panel's rectangle (L, R, C its middle, B its bottom) in its forms: the whole picture's and a stacked half's, or
    // one of two side by side (its parts tied to no side of the screen).
    struct PanelForm {
        int L = 0, R = 640, C = 320, B = 464;
        bool side = false;
        u8 right() const { return side ? 1 : 13; }
    };
    static PanelForm panel_form(const HudState& s) {
        if (s.split == 1) return {0, 640, 320, 464 - 240, false}; // (the panel is drawn 240 higher: 0x3A23C0)
        if (s.split == 2) { // (213, 464, 426 wide, tied to the left)
            const int push = int(std::lround(race::anchor_push(game_area::side())));
            return {-push, 426 - push, 213 - push, 464, true};
        }
        return {};
    }
    void draw_chase_panel(const HudState& s);
    void draw_hybrid_panel(const HudState& s);
    void draw_driver_panel(const HudState& s);
    void draw_bars(const HudState& s, float x, float y);
    void draw_suggested_gear(const DisplayRect& box, const HudState& s);
    // A round meter's shape (RaceRoundMeterBase): the pivot's offset from the rectangle's middle, the radius, the needle's
    // ends along it and its half widths at the base and the tip (all times the radius).
    struct DialShape {
        float ox = 0, oy = 15, radius = 60;
        float tail = -0.3097f, tip = 0.9613f, base_width = 0.02256f, tip_width = 0.01288f;
    };
    void draw_dial(const DisplayRect& at, const std::string& face, const DialShape& shape, float value, float min, float max, float a0,
                   float a1, float red_from, float& last_angle, float opacity);
    void draw_gear(const DisplayRect& box, const HudState& s);
    void draw_clutch(const DisplayRect& box, const HudState& s);
    void draw_small_parts(const HudState& s, bool driver);
    void draw_steering(const HudState& s);
    void draw_shift_lamp(const HudState& s, bool driver);
    void draw_odometer(const HudState& s, float x = 320 - 103, float y = 452 - 45);
    void draw_bspec(const HudState& s, const std::string& help);
    void draw_fuel(const HudState& s, const DisplayPlace& place);
    void draw_level(const DisplayPlace& place, float level, u32 tint, float opacity);
    void draw_tooltip(const std::string& words, float opacity);
    // Text in GT4's menu layout with the pad's buttons ("%Bc"), from (x, baseline y).
    void draw_menu_text(const char* font_name, int variant, float x, float y, gt3r::text::HAlign align, u32 color, float opacity, const std::string& s,
                        float max_width = 0, float scale_x = 1, float scale_y = 1);
    void fill(const DisplayRect& at, u8 red, u8 green, u8 blue, float alpha) {
        triangles({vertex(at.x, at.y, red, green, blue, alpha), vertex(at.x + at.w, at.y, red, green, blue, alpha), vertex(at.x + at.w, at.y + at.h, red, green, blue, alpha),
                   vertex(at.x, at.y, red, green, blue, alpha), vertex(at.x + at.w, at.y + at.h, red, green, blue, alpha), vertex(at.x, at.y + at.h, red, green, blue, alpha)});
    }
    std::string speed_text(const HudState& s) const {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%3d", int(std::lround(std::fabs(s.speed) * (mph ? 2.2369363f : 3.6f))));
        return buf;
    }
    // ---- The display after Gran Turismo 7's (ours, by FLA-FLAN: pull request 64; [video] race_display = gt7) ----
    // Drawn with the disc's fonts and shapes alone, in place of the disc's layout in a normal race: position/lap top left, the
    // leaderboard under them, the lap timer in a pill at the top middle, the course
    // map top right, a digital cluster bottom middle in the chase views and the
    // analog cluster (white speedometer, red-ring tachometer) in the driver's views.
    static constexpr u32 kGt7White = 0x80FFFFFFu, kGt7Red = 0x800000E6u, kGt7Black = 0x80000000u;
    // How far the parts at the left (-) and the right (+) move out on the picture shown.
    static float gt7_push() { return race::anchor_push(game_area::side()); }
    // A line no wider than `room`.
    void gt7_fit(const FontSpec& f, float x, float y, int flags, u32 color, float opacity, const std::string& text, float room) {
        const float w = text_width(f, text);
        draw_text(f, x, y, flags, color, opacity, text, w > room && w > 0 ? room / w : 1);
    }
    void gt7_rev_segments(float x, float y, float w, const HudState& s) {
        const float lit = race::rev_bar_fraction(s.rpm, s.red_line);
        const int n = 40;
        for (int i = 0; i < n; ++i) {
            const float sx = x + w * float(i) / n, sw = w / n - 1.2f;
            const float t = float(i) / float(n - 1);
            const u8 r = u8(244 - 12 * t), g = u8(114 - 114 * t), b = u8(182 - 164 * t); // pink to red
            const bool on = float(i) / n < lit;
            fill({sx, y, sw, 5}, r, g, b, s.opacity * (on ? 1.0f : 0.22f));
        }
    }
    std::string gt7_gear(const HudState& s) const {
        if (s.gear < 0) return "R";
        if (s.gear == 0) return "N";
        if (s.stepless) return "C";
        return std::to_string(std::clamp(s.gear, 1, 9));
    }
    void gt7_cluster(const HudState& s, float cx, float top, float w, float h, int digits) { // (`digits`: the figures' size, %)
        const float o = s.opacity, x0 = cx - w / 2; // (nothing behind the gauges: the road shows through)
        gt7_rev_segments(x0 + 14, top - 7, w - 28, s);
        const FontSpec big = font("FC_48", digits);
        std::string speed = speed_text(s);
        speed.erase(0, speed.find_first_not_of(' '));
        gt7_fit(big, cx - 6, top + h - 17, kEndsAtPen, kGt7White, o, speed, w / 2 - 14);
        draw_text(big, cx + 14, top + h - 17, 0, kGt7White, o, gt7_gear(s));
        fill({cx + 2, top + 12, 1.5f, h - 22}, 255, 255, 255, o * 0.5f);
        draw_text(font("hm_16", 80, 1), cx - 8, top + h - 4, kEndsAtPen, kTextGray, o, mph ? "mph" : "km/h");
        if (s.suggested_gear > 0 && s.suggested_gear != s.gear)
            draw_text(font("FC_26", 90), cx + 48, top + h - 17, 0, kGt7Red, o * (s.suggested_blink ? 0.45f : 1.0f),
                      std::to_string(std::clamp(s.suggested_gear, 1, 9)));
        if (s.shift_lamp) fill({cx - 3, top + 4, 6, 6}, 232, 0, 18, o);
        if (s.clutch_shown) draw_clutch({cx - 40, top + h + 3, 80, 3}, s);
    }
    void gt7_pedals(const HudState& s, float x, float y, float h) {
        auto bar = [&](float bx, float v, u8 r, u8 g, u8 b) {
            fill({bx, y, 5, h}, 255, 255, 255, s.opacity * 0.18f);
            const float fh = h * std::clamp(v, 0.0f, 1.0f);
            if (fh > 0) fill({bx, y + h - fh, 5, fh}, r, g, b, s.opacity);
        };
        bar(x, s.brake, 232, 0, 18);
        bar(x + 9, s.throttle, 255, 255, 255);
    }
    void gt7_fuel(const HudState& s) {
        if (!s.fuel_on && !s.nitrous) return;
        constexpr float w = 64;
        const DisplayRect at = race::place_rect({0, 84, 448, 64, 28, 4, 1}, w, 28, true);
        const float x = at.x, y = at.y;
        if (s.fuel_on) {
            draw_text(font("hm_16", 75, 1), x, y, 0, kTextGray, s.opacity, "FUEL");
            fill({x, y + 4, w, 5}, 255, 255, 255, s.opacity * 0.18f);
            const float f = std::clamp(s.fuel, 0.0f, 1.0f);
            if (f > 0.25f) fill({x, y + 4, w * f, 5}, 255, 255, 255, s.opacity);
            else if (f > 0) fill({x, y + 4, w * f, 5}, 232, 0, 18, s.opacity);
        }
        if (s.nitrous) {
            fill({x, y + 13, w, 5}, 255, 255, 255, s.opacity * 0.18f);
            fill({x, y + 13, w * std::clamp(*s.nitrous, 0.0f, 1.0f), 5}, 244, 114, 182, s.opacity);
        }
    }
    void gt7_signs(const HudState& s, float x, float y) {
        static const char* kNames[3] = {"ASM", "BRAKE", "OIL"};
        for (int k = 0; k < 3; ++k)
            if (s.signs[k] > 0)
                draw_text(font("hm_16", 75, 1), x + 52 * k, y, 0, k == 0 ? kMeterBlue : kGt7Red, s.opacity, kNames[k]);
    }
    void draw_gt7_top(const HudState& s) {
        const float o = s.opacity, L = -gt7_push(), R = gt7_push();
        const DisplayRect map_box{498 + R, 14, 128, 104};
        draw_map(s, &map_box);
        if (s.show_position && !s.license) {
            fill({L + 14, 14, 42, 42}, 10, 12, 16, o * 0.88f);
            gt7_fit(font("FC_48", 58), L + 35, 47, kCentered, kGt7White, o, std::to_string(std::clamp(s.place, 1, 99)), 36);
            draw_text(font("hm_16", 85, 1), L + 64, 27, 0, kGt7White, o, "POSITION");
            if (s.field_size > 1)
                draw_text(font("hn_20R"), L + 64, 50, 0, kGt7White, o, "/ " + std::to_string(s.field_size));
        }
        if (s.show_lap && !s.no_lap) {
            draw_text(font("hm_16", 85, 1), L + 150, 27, 0, kGt7White, o, "LAP");
            char buf[32];
            if (s.laps > 0) std::snprintf(buf, sizeof buf, "%d/%d", std::clamp(s.lap, 0, 999), s.laps);
            else std::snprintf(buf, sizeof buf, "%d", std::clamp(s.lap, 0, 999));
            draw_text(font("hn_20R", 115), L + 150, 50, 0, kGt7White, o, buf);
        }
        if (s.show_time) {
            const float ty = s.driver_view || !s.touch_controls.empty() ? 84.0f : 16.0f; // (under the car's mirror and the touch controls' top row)
            draw_text(font("hn_20R", 110), 320, ty + 19, kCentered, kGt7White, o,
                      race::format_lap_time(s.lap_ms >= 0 ? s.lap_ms : s.total_ms));
            // Best and last lap (a long race's: the race's time), small dark rows under the map; above an online race's list of players.
            auto row = [&](float y, const char* label, s64 ms) {
                fill({R + 498, y, 128, 18}, 10, 12, 16, o * 0.66f);
                draw_text(font("hm_16", 72, 1), R + 504, y + 13, 0, kTextGray, o, label);
                draw_text(font("hn_20R", 82), R + 620, y + 14, kEndsAtPen, kGt7White, o, race::format_lap_time(ms));
            };
            row(120, "BEST", s.best_ms);
            if (s.total_display) row(139, "TOTAL", s.total_ms);
            else row(139, "LAST", s.last_ms);
        }
        draw_gt7_leaderboard(s);
        {
            const EdgeScope middle(0);
            draw_words(s);
        }
        draw_refuel(s);
        const EdgeScope bottom(1);
        draw_status(s, 320, s.driver_view ? 330.0f : 378.0f);
    }
    void draw_gt7_leaderboard(const HudState& s) {
        if (s.standings.size() < 2 || s.license) return;
        const float o = s.opacity, L = -gt7_push();
        // GT7's tower: the first three, then the cars around the player.
        std::vector<const HudState::Standing*> rows;
        const int me = std::clamp(s.place, 1, int(s.standings.size()));
        for (const auto& st : s.standings) {
            const bool keep = st.place <= 3 || (st.place >= me - 2 && st.place <= me + 2) ||
                              int(s.standings.size()) <= 10;
            if (keep) rows.push_back(&st);
        }
        float y = 66;
        int last_place = 0;
        for (const HudState::Standing* st : rows) {
            if (last_place && st->place > last_place + 1) y += 6; // a break in the tower
            last_place = st->place;
            if (st->player) {
                fill({L + 14, y, 158, 17}, 240, 242, 245, o * 0.95f);
                if (st->gap_ms > 0) fill({L + 172, y, 52, 17}, 214, 0, 16, o * 0.95f);
            } else {
                fill({L + 14, y, 158, 17}, 12, 15, 20, o * 0.62f);
            }
            fill({L + 14, y, 22, 17}, 8, 10, 14, o * 0.85f);
            draw_text(font("hn_20R", 82), L + 25, y + 13, kCentered, kGt7White, o, std::to_string(st->place));
            const FontSpec names = font("hm_16", 78, 1), gaps = font("hm_16", 70, 1);
            float room = 126; // (the name's: what the gap leaves of the row)
            if (st->gap_ms > 0) {
                char buf[24];
                std::snprintf(buf, sizeof buf, "+%.3f", double(st->gap_ms) / 1000.0);
                gt7_fit(gaps, L + (st->player ? 220.0f : 168.0f), y + 13, kEndsAtPen, st->player ? kGt7White : kTextGray, o, buf, 44);
                if (!st->player) room -= std::min(text_width(gaps, buf), 44.0f) + 5;
            }
            gt7_fit(names, L + 42, y + 13, 0, st->player ? kGt7Black : kGt7White, o, st->name, room);
            y += 19;
            if (y > 300) break;
        }
    }
    // The part of a glyph's cell that is drawn on, as shares of the cell.
    struct Ink {
        float x0 = 0, y0 = 0, x1 = 1, y1 = 1;
    };
    std::map<std::tuple<const gt3r::text::LatinFont*, int, u32>, Ink> inks;
    const Ink& glyph_ink(const menu::PlacedGlyph& g, int variant) {
        const auto [it, first] = inks.try_emplace({g.font, variant, u32(g.sx) << 16 | g.sy});
        if (!first) return it->second;
        const gt3r::Tex1::Image& img = menu::shown_atlas(*g.font, variant);
        SDL_FRect src{float(g.sx), float(g.sy), float(g.sw), float(g.sh)};
        scale_to_atlas(src, *g.font, variant);
        const int left = int(src.x), top = int(src.y), w = int(src.w), h = int(src.h);
        if (w <= 0 || h <= 0 || left + w > int(img.width) || top + h > int(img.height)) return it->second;
        int x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (reinterpret_cast<const u8*>(&img.rgba[(size_t(top + y) * img.width + size_t(left + x))])[3] >= 96)
                    x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x + 1), y1 = std::max(y1, y + 1);
        if (x1 > x0 && y1 > y0) it->second = {float(x0) / float(w), float(y0) / float(h), float(x1) / float(w), float(y1) / float(h)};
        return it->second;
    }
    // A number of a dial: every digit `height` high, whatever the font's cells leave round them. Its place is not taken to whole
    // pixels as the program's texts are (draw_text), so that the numbers of a ring all sit alike.
    struct DialNumber {
        menu::TextLayout lay;
        float middle_x = 0, middle_y = 0; // of what is drawn, in the layout
        float sx = 1, sy = 1;             // canvas units for one of the layout's
        float w = 0, h = 0;               // on the canvas
    };
    DialNumber dial_number(const FontSpec& f, const std::string& text, float height, float squeeze) {
        DialNumber n;
        if (!f.font) return n;
        const auto box = [&](const menu::TextLayout& lay) {
            DisplayRect b{1e9f, 1e9f, -1e9f, -1e9f}; // (w, h: the right and the bottom for now)
            for (const menu::PlacedGlyph& g : lay.glyphs) {
                if (!g.font || !g.sw || !g.sh) continue;
                const Ink& ink = glyph_ink(g, f.variant);
                b.x = std::min(b.x, g.x + g.w * ink.x0), b.w = std::max(b.w, g.x + g.w * ink.x1);
                b.y = std::min(b.y, g.y + g.h * ink.y0), b.h = std::max(b.h, g.y + g.h * ink.y1);
            }
            return b;
        };
        const DisplayRect zero = box(layout_line(f, "0")); // (every number's height and middle line)
        n.lay = layout_line(f, text);
        const DisplayRect b = box(n.lay);
        if (zero.h <= zero.y || b.w <= b.x) return n.lay.glyphs.clear(), n;
        n.sy = height / (zero.h - zero.y), n.sx = n.sy * (448.0f / 480.0f) * squeeze; // (a frame of 448 lines on the canvas' 480)
        n.middle_x = (b.x + b.w) / 2, n.middle_y = (zero.y + zero.h) / 2;
        n.w = (b.w - b.x) * n.sx, n.h = height;
        return n;
    }
    void draw_dial_number(const FontSpec& f, const DialNumber& n, float cx, float cy, u32 color, float opacity) {
        const Rgba8 c = text_color(color, opacity);
        const shape::Anchor anchor(to_ui(cx, 0).x);
        for (const menu::PlacedGlyph& g : n.lay.glyphs) {
            if (!g.font || !g.sw || !g.sh) continue;
            SDL_Texture*& atlas = atlases[{g.font, f.variant}];
            if (!atlas) atlas = make_texture(menu::shown_atlas(*g.font, f.variant));
            if (!atlas) continue;
            SDL_FRect src{float(g.sx), float(g.sy), float(g.sw), float(g.sh)};
            scale_to_atlas(src, *g.font, f.variant);
            SDL_SetTextureColorMod(atlas, c.r, c.g, c.b);
            SDL_SetTextureAlphaMod(atlas, c.a);
            const SDL_FRect dst = to_ui({cx + (g.x - n.middle_x) * n.sx, cy + (g.y - n.middle_y) * n.sy, g.w * n.sx, g.h * n.sy});
            shape::render_texture(r, atlas, &src, &dst);
        }
    }
    // How far a number's middle lies inside the ring its outer edge touches, toward `d` (a unit's way from the dial's middle):
    // between its box's reach and the oval's in it, as digits have round corners.
    static float dial_number_reach(const DialNumber& n, const SDL_FPoint& d) {
        const float a = std::fabs(d.x) * n.w / 2, b = std::fabs(d.y) * n.h / 2;
        return (a + b + std::hypot(a, b)) / 2;
    }
    void gt7_dial(const HudState& s, float cx, float cy, float radius, float value, float min, float max,
                  float a0, float a1, float step, float red_from, const char* unit, int divide) {
        const float o = s.opacity;
        auto dir = [](float degrees) { return SDL_FPoint{std::cos(degrees * kPi / 180), std::sin(degrees * kPi / 180)}; };
        auto angle_of = [&](float v) { return a0 + 90 + (a1 - a0) * (v - min) / (max - min); };
        // A part of the ring, from one value to another between two radii.
        std::vector<SDL_Vertex> v;
        auto band = [&](float from, float to, float r0, float r1, u8 r, u8 g, u8 b, float alpha) {
            const int steps = std::max(2, int(std::ceil(72 * (to - from) / (max - min))));
            for (int i = 0; i < steps; ++i) {
                const SDL_FPoint d0 = dir(angle_of(from + (to - from) * float(i) / float(steps))), d1 = dir(angle_of(from + (to - from) * float(i + 1) / float(steps)));
                const SDL_Vertex q[4] = {vertex(cx + d0.x * r0, cy + d0.y * r0, r, g, b, alpha), vertex(cx + d0.x * r1, cy + d0.y * r1, r, g, b, alpha),
                                         vertex(cx + d1.x * r1, cy + d1.y * r1, r, g, b, alpha), vertex(cx + d1.x * r0, cy + d1.y * r0, r, g, b, alpha)};
                v.insert(v.end(), {q[0], q[1], q[2], q[0], q[2], q[3]});
            }
        };
        // The ring is white up to the red line and red from there, over a red zone as wide as the original rev counter's.
        const float red = std::clamp(red_from, min, max);
        if (red > min) band(min, red, radius - 2.5f, radius, 245, 246, 248, o);
        if (red < max) {
            band(red, max, radius * 0.6833f, radius - 2.5f, 200, 0, 12, o * 0.6f);
            band(red, max, radius - 2.5f, radius, 232, 0, 18, o);
        }
        triangles(v);
        const FontSpec numbers = font("hm_16", 100, 1);
        for (float val = min; val <= max + 0.01f; val += step) {
            const SDL_FPoint d = dir(angle_of(val));
            const SDL_FPoint across{-d.y, d.x};
            const float tx = cx + d.x * (radius - 7), ty = cy + d.y * (radius - 7);
            triangles({vertex(tx - across.x, ty - across.y, 255, 255, 255, o), vertex(tx + across.x, ty + across.y, 255, 255, 255, o),
                       vertex(cx + d.x * radius, cy + d.y * radius, 255, 255, 255, o)});
            char buf[16];
            std::snprintf(buf, sizeof buf, "%d", int(std::lround(val)) / divide);
            // (every number the same size, its edge the same way in from the marks)
            const DialNumber n = dial_number(numbers, buf, 7.4f, 0.88f);
            const float at = radius - 7 - 3 - dial_number_reach(n, d);
            draw_dial_number(numbers, n, cx + d.x * at, cy + d.y * at, kGt7White, o);
        }
        draw_text(font("hm_16", 60, 1), cx, cy + 22, kCentered, kTextGray, o, unit); // (under the needle's middle, clear of the numbers)
        const SDL_FPoint d = dir(race::needle_angle(value, min, max, a0, a1));
        const SDL_FPoint n{-d.y, d.x};
        triangles({vertex(cx - d.x * radius * 0.18f - n.x * 2, cy - d.y * radius * 0.18f - n.y * 2, 232, 0, 18, o),
                   vertex(cx - d.x * radius * 0.18f + n.x * 2, cy - d.y * radius * 0.18f + n.y * 2, 232, 0, 18, o),
                   vertex(cx + d.x * radius * 0.92f, cy + d.y * radius * 0.92f, 232, 0, 18, o)});
        fill({cx - 3, cy - 3, 6, 6}, 255, 255, 255, o);
    }
    void draw_gt7_chase(const HudState& s) {
        gt7_cluster(s, 320, 398, 190, 58, 64);
        draw_tires(s, {0, 26, 456, 40, 68, 4, 1}); // (tied to the left: clear of the touch controls)
        gt7_fuel(s);
        gt7_pedals(s, 430, 398, 58);
        if (s.turbo) {
            const DialShape boost{.ox = 0, .oy = 0, .radius = 27, .tail = -0.5f, .tip = 0.85f, .base_width = 0.044f, .tip_width = 0.02752f};
            draw_dial({462, 398, 54, 54}, "boost", boost, s.boost, 0, 2.4f, 0, 216, 1e30f, needle_from[2], s.opacity);
        }
        gt7_signs(s, 470, 466);
    }
    void draw_gt7_driver(const HudState& s) {
        const float o = s.opacity;
        gt7_cluster(s, 320, 344, 146, 50, 50);
        const float unit = mph ? 2.2369363f : 3.6f;
        const int steps = std::clamp(int(s.top_speed * 1.1f / 22.2222f) + 1, 2, 4);
        if (const race::DialFace* f = race::pick_face(speed_faces, float(steps) * (mph ? 50.0f : 80.0f)))
            gt7_dial(s, 186, 416, 62, std::fabs(s.speed) * unit, f->min, f->max, 56, 276,
                     f->max >= 240 ? 40.0f : 20.0f, 1e30f, mph ? "mph" : "km/h", 1);
        const float revs = race::rev_counter_end(s.rev_dial);
        gt7_dial(s, 454, 416, 62, s.rpm, 0, revs, 84, 304, revs >= 12000 ? 2000.0f : 1000.0f, s.red_line, "x1000 rpm", 1000);
        needle_set = true;
        draw_tires(s, {0, 26, 456, 40, 68, 4, 1}); // (tied to the left: clear of the touch controls)
        gt7_fuel(s);
        gt7_pedals(s, 313, 402, 50);
        if (s.turbo) {
            const DialShape boost{.ox = 0, .oy = 0, .radius = 27, .tail = -0.5f, .tip = 0.85f, .base_width = 0.044f, .tip_width = 0.02752f};
            draw_dial({552, 398, 54, 54}, "boost", boost, s.boost, 0, 2.4f, 0, 216, 1e30f, needle_from[2], o);
        }
        gt7_signs(s, 400, 472);
        draw_odometer(s, 206, 452); // (in the speedometer's open part)
    }
    // ---- A mod's HUD (race/mod_hud.h; docs/MODDING.md "Mod HUDs") ----
    std::string mod_id;
    u32 mod_generation = 0;
    race::HudLayout mod_layout;
    std::map<std::string, Picture> mod_pictures; // by their paths in the HUD's folder
    bool mod_use_eurostile = false;
    EurostileFont eurostile_font;
    EurostileFont ui_font;
    SDL_Texture* radar_tex = nullptr; // 256x256 anti-aliased SDF radar background + rings + gradient crosshair
    const EurostileFont& active_ui_font() const { return ui_font.ready() ? ui_font : eurostile_font; }
    void drop_mod_hud() {
        for (auto& [name, p] : mod_pictures)
            if (p.texture) SDL_DestroyTexture(p.texture);
        mod_pictures.clear(), mod_layout = {}, mod_id.clear(), mod_use_eurostile = false;
        eurostile_font.destroy();
        ui_font.destroy();
        if (radar_tex) SDL_DestroyTexture(radar_tex), radar_tex = nullptr;
    }
    SDL_Texture* make_radar_sdf_texture() const {
        constexpr int kSz = 256;
        std::vector<u8> rgba(size_t(kSz) * size_t(kSz) * 4u, 0);
        const auto aa_ring = [](float dist, float r_target, float half_w, float aa) {
            const float d = std::fabs(dist - r_target);
            return std::clamp(1.0f - (d - half_w) / aa, 0.0f, 1.0f);
        };
        for (int y = 0; y < kSz; ++y) {
            const float v = (float(y) + 0.5f) / float(kSz) * 2.0f - 1.0f;
            for (int x = 0; x < kSz; ++x) {
                const float u = (float(x) + 0.5f) / float(kSz) * 2.0f - 1.0f;
                const float dist = std::sqrt(u * u + v * v);
                // Ultra-subtle dark navy radial gradient background fading smoothly to 0 at edge.
                const float bg_t = std::clamp((1.0f - dist) / 0.85f, 0.0f, 1.0f);
                const float bg_a = 0.28f * (bg_t * bg_t * (3.0f - 2.0f * bg_t));
                // Razor-sharp anti-aliased inner rings (0.34, 0.67).
                const float r1 = aa_ring(dist, 0.34f, 0.0085f, 0.011f) * 0.62f;
                const float r2 = aa_ring(dist, 0.67f, 0.0085f, 0.011f) * 0.48f;
                // Smooth 4-edge gradient crosshair fading to 0 at dist = 1.0.
                const float cf = std::pow(std::clamp(1.0f - dist * dist, 0.0f, 1.0f), 1.35f);
                const float ch_h = std::clamp(1.0f - (std::fabs(v) - 0.0075f) / 0.010f, 0.0f, 1.0f);
                const float ch_v = std::clamp(1.0f - (std::fabs(u) - 0.0075f) / 0.010f, 0.0f, 1.0f);
                const float cross = std::max(ch_h, ch_v) * cf * 0.68f;
                const float line_a = std::clamp(std::max(std::max(r1, r2), cross), 0.0f, 1.0f);
                const float out_a = line_a + bg_a * (1.0f - line_a);
                const size_t idx = (size_t(y) * size_t(kSz) + size_t(x)) * 4u;
                if (out_a > 1e-5f) {
                    const float inv = 1.0f / out_a;
                    const float bg_w = bg_a * (1.0f - line_a);
                    rgba[idx + 0] = u8(std::clamp(std::lround((255.0f * line_a + 10.0f * bg_w) * inv), 0l, 255l));
                    rgba[idx + 1] = u8(std::clamp(std::lround((255.0f * line_a + 16.0f * bg_w) * inv), 0l, 255l));
                    rgba[idx + 2] = u8(std::clamp(std::lround((255.0f * line_a + 28.0f * bg_w) * inv), 0l, 255l));
                    rgba[idx + 3] = u8(std::clamp(std::lround(out_a * 255.0f), 0l, 255l));
                }
            }
        }
        SDL_Texture* tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, kSz, kSz);
        if (!tex) return nullptr;
        SDL_UpdateTexture(tex, nullptr, rgba.data(), kSz * 4);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
        return tex;
    }
    static SDL_FColor mod_color(const race::HudColor& c, float opacity) {
        return {float(c.r) / 255, float(c.g) / 255, float(c.b) / 255, std::clamp(float(c.a) / 255 * opacity, 0.0f, 1.0f)};
    }
    static u32 mod_text_color(const race::HudColor& c) { return u32(c.r) | u32(c.g) << 8 | u32(c.b) << 16 | u32((c.a * 128 + 127) / 255) << 24; }
    static SDL_FColor mix(const SDL_FColor& a, const SDL_FColor& b, float t) {
        return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
    }
    // Four corners of the canvas (in turn round it), with a texture's part `src` (0 .. 1) when there is one.
    void mod_quad(const SDL_FPoint (&at)[4], const SDL_FColor (&color)[4], SDL_Texture* texture = nullptr, const SDL_FRect& src = {0, 0, 1, 1}) {
        SDL_Vertex v[4]{};
        const SDL_FPoint uv[4] = {{src.x, src.y}, {src.x + src.w, src.y}, {src.x + src.w, src.y + src.h}, {src.x, src.y + src.h}};
        for (int i = 0; i < 4; ++i) v[i].position = to_ui(at[i].x, at[i].y), v[i].color = color[i], v[i].tex_coord = uv[i];
        static constexpr int kOrder[6] = {0, 1, 2, 0, 2, 3};
        SDL_RenderGeometry(r, texture, v, 4, kOrder, 6);
    }
    void mod_box(const DisplayRect& b, const SDL_FColor& c, SDL_Texture* texture = nullptr, const SDL_FRect& src = {0, 0, 1, 1}) {
        mod_quad({{b.x, b.y}, {b.x + b.w, b.y}, {b.x + b.w, b.y + b.h}, {b.x, b.y + b.h}}, {c, c, c, c}, texture, src);
    }
    static SDL_FPoint mod_direction(float degrees) { return {std::sin(degrees * kPi / 180), -std::cos(degrees * kPi / 180)}; } // (0: up)
    // A ring's part from `a` to `b` of its way (0 .. 1).
    void mod_ring(const race::HudPart& p, float cx, float a, float b, const SDL_FColor& c) {
        if (b <= a || c.a <= 0) return;
        const float sweep = p.to - p.from;
        const int n = std::clamp(int(std::ceil(std::fabs(sweep) * (b - a) / 4)), 1, 180);
        const float inner = std::max(0.0f, p.radius - p.thickness);
        std::vector<SDL_Vertex> v;
        v.reserve(size_t(n) * 6);
        const auto corner = [&](const SDL_FPoint& d, float at) {
            SDL_Vertex q{};
            q.position = to_ui(cx + d.x * at, p.y + d.y * at), q.color = c;
            return q;
        };
        for (int i = 0; i < n; ++i) {
            const SDL_FPoint d0 = mod_direction(p.from + sweep * (a + (b - a) * float(i) / float(n)));
            const SDL_FPoint d1 = mod_direction(p.from + sweep * (a + (b - a) * float(i + 1) / float(n)));
            const SDL_Vertex q[4] = {corner(d0, inner), corner(d0, p.radius), corner(d1, p.radius), corner(d1, inner)};
            v.insert(v.end(), {q[0], q[1], q[2], q[0], q[2], q[3]});
        }
        triangles(v);
    }
    FontSpec mod_font(const std::string& name, float size) {
        if (name == "title") return font("hb_24", size, 1);
        if (name == "times") return font("hn_20R", size);
        if (name == "digits") return font("FC_26", size);
        if (name == "big_digits") return font("FC_48", size);
        if (name == "meter") return font("GT4meter", size, 1);
        return font("hm_16", size, 1);
    }
    static float mod_font_px(const std::string& name, float size) {
        const float base = name == "title"        ? 22.0f
                           : name == "times"      ? 19.0f
                           : name == "digits"     ? 24.0f
                           : name == "big_digits" ? 44.0f
                           : name == "meter"      ? 20.0f
                                                  : 15.0f;
        return base * size / 100.0f;
    }
    float mod_text_width(const std::string& font_name, float size, const FontSpec& f, const std::string& s) const {
        if (mod_use_eurostile && eurostile_font.ready()) {
            const EurostileFont& use_f = font_name == "ui" ? active_ui_font() : eurostile_font;
            return use_f.measure(mod_font_px(font_name, size), s);
        }
        return text_width(f, s);
    }
    // A line no wider than `room` (0: as wide as it is).
    void mod_line(const FontSpec& f, float x, float y, int flags, const race::HudColor& c, float opacity, const std::string& s, float room, float shadow = 0,
                  float eurostile_px = 0, bool use_ui_font = false) {
        if (mod_use_eurostile && eurostile_font.ready() && eurostile_px > 0) {
            const EurostileFont& use_f = use_ui_font ? active_ui_font() : eurostile_font;
            const float w = room > 0 ? use_f.measure(eurostile_px, s) : 0;
            const float x_scale = (room > 0 && w > room) ? room / w : 1.0f;
            const int align = (flags & 3) == kCentered ? 2 : (flags & 3) == kEndsAtPen ? 1 : 0;
            const SDL_FColor fc = mod_color(c, opacity);
            std::string shown = s;
            std::replace(shown.begin(), shown.end(), '\x7F', '-'); // (an empty time: the disc fonts' dash, which this one lacks)
            use_f.draw(r, eurostile_px, x, y, align, fc, shown, x_scale, shadow, [](float cx, float cy) { return to_ui(cx, cy); });
            return;
        }
        const float w = room > 0 ? text_width(f, s) : 0;
        draw_text(f, x, y, flags, mod_text_color(c), opacity, s, w > room ? room / w : 1, shadow);
    }
    race::HudValues mod_values(const HudState& s) const {
        using V = race::HudValue;
        race::HudValues v{};
        const auto set = [&](V at, float value) { v[size_t(at)] = std::isfinite(value) ? value : 0; };
        const float unit = mph ? 2.2369363f : 3.6f;
        const int steps = std::clamp(int(s.top_speed * 1.1f / 22.2222f) + 1, 2, 4); // (as the driver's panel picks its face)
        const race::DialFace* speed_face = race::pick_face(speed_faces, float(steps) * (mph ? 50.0f : 80.0f));
        set(V::Speed, std::fabs(s.speed) * unit), set(V::SpeedMax, speed_face ? speed_face->max : s.top_speed * 1.1f * unit);
        set(V::Rpm, s.rpm), set(V::RedLine, s.red_line), set(V::RpmMax, race::rev_counter_end(s.rev_dial));
        set(V::Revs, race::rev_bar_fraction(s.rpm, s.red_line));
        set(V::Gear, float(s.gear)), set(V::SuggestedGear, s.suggested_gear > 0 && s.suggested_gear != s.gear ? float(s.suggested_gear) : 0);
        set(V::Throttle, s.throttle), set(V::Brake, s.brake), set(V::Clutch, s.clutch), set(V::Steering, s.steering.value_or(0));
        set(V::SideForce, s.lateral_g), set(V::Boost, s.boost), set(V::Fuel, s.fuel), set(V::Nitrous, s.nitrous.value_or(0));
        set(V::Place, float(s.place)), set(V::Cars, float(s.field_size)), set(V::Lap, float(s.lap)), set(V::Laps, float(s.laps));
        set(V::Turbo, s.turbo), set(V::HasNitrous, s.nitrous.has_value()), set(V::HasFuel, s.fuel_on), set(V::HasTires, s.tires_on);
        set(V::HasClutch, s.clutch_shown), set(V::ShiftLamp, s.shift_lamp);
        set(V::Asm, s.signs[0] > 0), set(V::AsmActive, s.signs[0] == 3), set(V::BrakeSign, s.signs[1] > 0), set(V::OilSign, s.signs[2] > 0), set(V::Headlamp, s.lamps_on);
        set(V::Driver, s.driver_view), set(V::Chase, !s.driver_view), set(V::Touch, !s.touch_controls.empty()), set(V::Mph, mph);
        set(V::Online, !s.letters.empty()), set(V::LongRace, s.total_display), set(V::Leader, s.place == 1);
        return v;
    }
    // A text's words now; empty when one of them has nothing to say (no car ahead, a gap not known): the text is not drawn.
    std::string mod_words(const HudState& s, const race::HudValues& v, const race::HudPart& p) const {
        using W = race::HudWord;
        const auto whole = [&](race::HudValue at) { return std::to_string(int(std::lround(v[size_t(at)]))); };
        const HudState::Standing* me = nullptr;
        for (const auto& st : s.standings)
            if (st.player) me = &st;
        const auto other = [&](int by) { // (the car `by` places on)
            const int at = me ? me->place - 1 + by : -1;
            return at >= 0 && at < int(s.standings.size()) ? &s.standings[size_t(at)] : nullptr;
        };
        const auto seconds = [](s64 ms) {
            char b[24];
            std::snprintf(b, sizeof b, "%.3f", double(ms) / 1000);
            return std::string(b);
        };
        const auto gap = [&](const HudState::Standing* o) {
            return o && o->gap_ms >= 0 && me->gap_ms >= 0 ? seconds(std::abs(o->gap_ms - me->gap_ms)) : std::string();
        };
        const auto name = [](const HudState::Standing* o) { return o ? o->name : std::string(); };
        const auto word = [&](W w) -> std::string {
            switch (w) {
            case W::Speed: return whole(race::HudValue::Speed);
            case W::SpeedUnit: return mph ? "mph" : "km/h";
            case W::Rpm: return whole(race::HudValue::Rpm);
            case W::Gear: return gt7_gear(s);
            case W::SuggestedGear: return v[size_t(race::HudValue::SuggestedGear)] > 0 ? whole(race::HudValue::SuggestedGear) : std::string();
            case W::Place: return std::to_string(s.place);
            case W::Cars: return std::to_string(s.field_size);
            case W::Lap: return std::to_string(std::max(s.lap, 0));
            case W::Laps: return s.laps > 0 ? std::to_string(s.laps) : std::string();
            case W::LapTime: return race::format_lap_time(s.lap_ms);
            case W::BestTime: return race::format_lap_time(s.best_ms);
            case W::LastTime: return race::format_lap_time(s.last_ms);
            case W::TotalTime: return race::format_lap_time(s.total_ms);
            case W::Odometer: return std::to_string(s.odometer_m ? int(race::odometer_figure(*s.odometer_m, mph)) : int(s.trip_m / (mph ? 1609.344f : 1000.0f)));
            case W::Fuel: return std::to_string(int(std::lround(std::clamp(s.fuel, 0.0f, 1.0f) * 100)));
            case W::Boost: {
                char b[16];
                std::snprintf(b, sizeof b, "%.1f", double(s.boost));
                return b;
            }
            case W::GapLeader: return me && me->gap_ms > 0 ? seconds(me->gap_ms) : std::string();
            case W::GapAhead: return gap(other(-1));
            case W::GapBehind: return gap(other(1));
            case W::NameAhead: return name(other(-1));
            case W::NameBehind: return name(other(1));
            case W::Count: break;
            }
            return {};
        };
        std::string out;
        for (const race::HudPart::Piece& piece : p.text) {
            if (!piece.word) {
                out += piece.words;
                continue;
            }
            const std::string w = word(*piece.word);
            if (w.empty()) return {};
            out += w;
        }
        return out;
    }
    void mod_bar(const race::HudPart& p, const DisplayRect& b, const race::HudValues& v, float o) {
        using Toward = race::HudPart::Toward;
        const float lo = p.min.of(v), hi = p.max.of(v);
        float lit = race::hud_share(p.value.of(v), lo, hi);
        const bool gt7_sucks_revs = mod_use_eurostile && p.name == "bar revs" && hi > 0;
        if (gt7_sucks_revs) {
            // Adaptive GT7-style high-RPM bar:
            //   stock/low-redline (<= 6500 RPM): starts at 45% red_line
            //   sport (6500..8000 RPM): smoothly blends 45% -> 60%
            //   race/GT (>= 8000 RPM): starts at 60% red_line (matches GT7 chase-cam focus)
            const float start_frac = std::clamp(0.45f + 0.15f * (hi - 6500.0f) / 1500.0f, 0.45f, 0.60f);
            lit = race::hud_share(p.value.of(v), hi * start_frac, hi * 1.02f);
        }
        const float red = p.red_from ? race::hud_share(p.red_from->of(v), lo, hi) : 2.0f;
        const bool across = p.toward == Toward::Right || p.toward == Toward::Left, turned = p.toward == Toward::Left || p.toward == Toward::Up;
        // The bar's piece from `from` to `to` of its way.
        const auto piece = [&](float from, float to) {
            if (turned) std::tie(from, to) = std::pair(1 - to, 1 - from);
            return across ? DisplayRect{b.x + b.w * from, b.y, b.w * (to - from), b.h} : DisplayRect{b.x, b.y + b.h * from, b.w, b.h * (to - from)};
        };
        if (!p.picture.empty()) {
            const Picture& pic = mod_pictures[p.picture];
            if (p.back.a) mod_box(b, mod_color(p.back, o), pic.texture);
            if (!pic.texture || lit <= 0) return;
            const DisplayRect at = piece(0, lit);
            SDL_FColor fill_c = mod_color(p.color, o);
            if (gt7_sucks_revs && lit > 0.85f) {
                // Smooth pink (#E39BE0) -> red (#FF2030) transition approaching redline.
                const float blend = std::clamp((lit - 0.85f) / 0.15f, 0.0f, 1.0f);
                const SDL_FColor red_c{1.0f, 32.0f / 255.0f, 48.0f / 255.0f, fill_c.a};
                fill_c = mix(fill_c, red_c, blend);
            }
            return mod_box(at, fill_c, pic.texture, {(at.x - b.x) / b.w, (at.y - b.y) / b.h, at.w / b.w, at.h / b.h});
        }
        const SDL_FColor start = mod_color(p.color, o), end = mod_color(p.color_to.value_or(p.color), o), past = mod_color(p.red, o), back = mod_color(p.back, o);
        if (p.segments > 0) {
            const float gap = std::min(p.gap / (across ? b.w : b.h), 0.9f / float(p.segments));
            for (int i = 0; i < p.segments; ++i) {
                const float from = float(i) / float(p.segments), to = float(i + 1) / float(p.segments);
                const SDL_FColor& c = from >= lit ? back : from >= red ? past : mix(start, end, p.segments > 1 ? float(i) / float(p.segments - 1) : 0);
                if (c.a > 0) mod_box(piece(from, to - gap), c);
            }
            return;
        }
        if (back.a > 0) mod_box(b, back);
        const auto shaded = [&](float from, float to, SDL_FColor c0, SDL_FColor c1) {
            if (to <= from) return;
            const DisplayRect q = piece(from, to);
            if (turned) std::swap(c0, c1);
            const SDL_FPoint at[4] = {{q.x, q.y}, {q.x + q.w, q.y}, {q.x + q.w, q.y + q.h}, {q.x, q.y + q.h}};
            if (across) mod_quad(at, {c0, c1, c1, c0});
            else mod_quad(at, {c0, c0, c1, c1});
        };
        const float plain = std::min(lit, red);
        shaded(0, plain, start, mix(start, end, plain));
        shaded(red, lit, past, past);
    }
    void mod_needle(const race::HudPart& p, float cx, const race::HudValues& v, float o) {
        const float angle = p.from + (p.to - p.from) * race::hud_share(p.value.of(v), p.min.of(v), p.max.of(v));
        const SDL_FPoint up = mod_direction(angle), right{-up.y, up.x};
        const auto at = [&](float across, float along) { return SDL_FPoint{cx + right.x * across + up.x * along, p.y + right.y * across + up.y * along}; };
        const SDL_FColor c = mod_color(p.color, o);
        if (!p.picture.empty()) { // (drawn pointing up, turned about its pivot)
            const Picture& pic = mod_pictures[p.picture];
            if (!pic.texture) return;
            const float w = p.w > 0 ? p.w : pic.w, h = p.h > 0 ? p.h : pic.h, l = -p.pivot_x, t = p.pivot_y;
            return mod_quad({at(l, t), at(l + w, t), at(l + w, t - h), at(l, t - h)}, {c, c, c, c}, pic.texture);
        }
        const float half = p.width / 2;
        mod_quad({at(-half / 3, p.length), at(half / 3, p.length), at(half, -p.tail), at(-half, -p.tail)}, {c, c, c, c});
    }
    void mod_scale(const race::HudPart& p, float cx, const race::HudValues& v, float o) {
        const float lo = p.min.of(v), hi = p.max.of(v), red = p.red_from ? p.red_from->of(v) : 1e30f;
        const FontSpec f = mod_font(p.font, p.size);
        for (const float mark : race::hud_marks(lo, hi, p.step.of(v))) {
            const SDL_FPoint d = mod_direction(p.from + (p.to - p.from) * race::hud_share(mark, lo, hi)), n{-d.y * 0.6f, d.x * 0.6f};
            const race::HudColor& color = mark >= red ? p.red : p.color;
            const SDL_FColor c = mod_color(color, o);
            const float r0 = p.radius - p.tick, r1 = p.radius;
            if (p.tick > 0)
                mod_quad({{cx + d.x * r0 - n.x, p.y + d.y * r0 - n.y}, {cx + d.x * r1 - n.x, p.y + d.y * r1 - n.y}, {cx + d.x * r1 + n.x, p.y + d.y * r1 + n.y}, {cx + d.x * r0 + n.x, p.y + d.y * r0 + n.y}},
                         {c, c, c, c});
            if (p.inset <= 0) continue; // (no numbers)
            char words[16];
            std::snprintf(words, sizeof words, "%d", int(std::lround(mark / p.divide)));
            mod_line(f, cx + d.x * (p.radius - p.inset), p.y + d.y * (p.radius - p.inset) + 4 * p.size / 78, kCentered, color, o, words, 0, 0,
                     mod_use_eurostile ? mod_font_px(p.font, p.size) : 0.0f);
        }
    }
    void mod_leaderboard(const race::HudPart& p, float x, float y, const HudState& s) {
        if (s.standings.size() < 2) return;
        const float o = s.opacity;
        const int count = int(s.standings.size());
        const int me_place = std::clamp(s.place, 1, count);
        if (mod_use_eurostile && eurostile_font.ready()) {
            // GT7-style standings tower: separate bordered number box, UI font names elided with "...",
            // slim ahead/behind gap strips attached directly above/below player row, red leader badge protruding right.
            const auto ui_pt = [](float cx, float cy) { return to_ui(cx, cy); };
            const EurostileFont& nf = active_ui_font();
            const float num_w = 19.0f, rh = p.row_height > 0 ? p.row_height : 17.0f, gap_h = 12.5f;
            const float row_x = x + num_w + 2.0f, row_w = std::max(40.0f, p.w - num_w - 2.0f);
            const SDL_FColor bg_num{10.0f / 255.0f, 14.0f / 255.0f, 22.0f / 255.0f, 168.0f / 255.0f * o};
            const SDL_FColor bg_gap{8.0f / 255.0f, 12.0f / 255.0f, 20.0f / 255.0f, 178.0f / 255.0f * o};
            const SDL_FColor bg_row = mod_color(p.color, o);
            const SDL_FColor bg_own = mod_color(p.own_color, o);
            const SDL_FColor line_c{1.0f, 1.0f, 1.0f, 0.16f * o};
            const SDL_FColor border_c{1.0f, 1.0f, 1.0f, 0.25f * o};
            const SDL_FColor border_own{1.0f, 1.0f, 1.0f, 0.92f * o};
            const SDL_FColor red_c{200.0f / 255.0f, 20.0f / 255.0f, 32.0f / 255.0f, 230.0f / 255.0f * o};
            const auto fmt_gap = [](s64 ms, bool plus) {
                char b[24];
                std::snprintf(b, sizeof b, "%s %.3f", plus ? "+" : "-", double(std::abs(ms)) / 1000.0);
                return std::string(b);
            };
            const auto stroke_rect = [&](float rx, float ry, float rw, float rhh, float t, const SDL_FColor& c) {
                mod_box({rx, ry, rw, t}, c);
                mod_box({rx, ry + rhh - t, rw, t}, c);
                mod_box({rx, ry, t, rhh}, c);
                mod_box({rx + rw - t, ry, t, rhh}, c);
            };
            int last = 0;
            for (const int place : race::hud_board(count, me_place, p.rows)) {
                const HudState::Standing& st = s.standings[size_t(place - 1)];
                if (last && place > last + 1) y += 4.0f;
                last = place;
                const bool is_me = st.player;
                // Gap to car directly ahead, attached above player row.
                if (is_me && place > 1) {
                    const HudState::Standing& ahead = s.standings[size_t(place - 2)];
                    if (st.gap_ms >= 0 && ahead.gap_ms >= 0) {
                        const std::string gs = fmt_gap(st.gap_ms - ahead.gap_ms, true);
                        mod_box({row_x, y, row_w, gap_h}, bg_gap);
                        eurostile_font.draw(r, 7.8f, row_x + row_w - 5.0f, y + 9.2f, 1, {0.95f, 0.96f, 0.98f, o}, gs, 1.0f, 0.0f, ui_pt);
                        y += gap_h;
                    }
                }
                // Separate bordered number box on the left.
                mod_box({x, y, num_w, rh}, is_me ? bg_own : bg_num);
                stroke_rect(x, y, num_w, rh, is_me ? 1.0f : 0.6f, is_me ? border_own : border_c);
                const SDL_FColor tc = is_me ? mod_color(p.own_text, o) : mod_color(p.text_color, o);
                nf.draw(r, 9.6f, x + num_w * 0.5f, y + rh * 0.5f + 3.4f, 2, tc, std::to_string(place), 1.0f, 0.0f, ui_pt);
                // Main name row (UI font, elided with "..." inside row_w).
                mod_box({row_x, y, row_w, rh}, is_me ? bg_own : bg_row);
                mod_box({row_x, y + rh - 0.6f, row_w, 0.6f}, line_c);
                const float max_nw = std::max(10.0f, row_w - 11.0f);
                std::string shown = st.name;
                if (nf.measure(9.2f, shown) > max_nw) {
                    while (!shown.empty() && nf.measure(9.2f, shown + "...") > max_nw) shown.pop_back();
                    if (!shown.empty()) shown += "...";
                }
                if (!shown.empty()) nf.draw(r, 9.2f, row_x + 5.5f, y + rh * 0.5f + 3.2f, 0, tc, shown, 1.0f, 0.0f, ui_pt);
                // Red leader gap badge protruding right of player row when not P1.
                if (is_me && place > 1 && st.gap_ms > 0) {
                    const std::string ls = fmt_gap(st.gap_ms, true);
                    const float bw = 54.0f;
                    mod_box({row_x + row_w, y, bw, rh}, red_c);
                    eurostile_font.draw(r, 8.6f, row_x + row_w + bw * 0.5f, y + rh * 0.5f + 3.0f, 2, {1.0f, 1.0f, 1.0f, o}, ls, 1.0f, 0.0f, ui_pt);
                }
                y += rh;
                // Gap to car directly behind, attached below player row.
                if (is_me && place < count) {
                    const HudState::Standing& behind = s.standings[size_t(place)];
                    if (st.gap_ms >= 0 && behind.gap_ms >= 0) {
                        const std::string gs = fmt_gap(behind.gap_ms - st.gap_ms, false);
                        mod_box({row_x, y, row_w, gap_h}, bg_gap);
                        eurostile_font.draw(r, 7.8f, row_x + row_w - 5.0f, y + 9.2f, 1, {0.95f, 0.96f, 0.98f, o}, gs, 1.0f, 0.0f, ui_pt);
                        y += gap_h + 1.5f;
                    } else {
                        y += 1.5f;
                    }
                } else {
                    y += 1.5f;
                }
            }
            return;
        }
        const float h = p.row_height, line = h * 0.75f;
        const FontSpec names = mod_font(p.font, p.size);
        const float number = std::min(h * 1.3f, p.w * 0.25f), gap_room = p.w * 0.3f;
        int last = 0;
        for (const int place : race::hud_board(count, me_place, p.rows)) {
            const HudState::Standing& st = s.standings[size_t(place - 1)];
            if (last && place > last + 1) y += h * 0.3f; // (places left out)
            last = place;
            const race::HudColor& words = st.player ? p.own_text : p.text_color;
            if (const race::HudColor& row = st.player ? p.own_color : p.color; row.a) mod_box({x, y, p.w, h - 1}, mod_color(row, o));
            mod_line(names, x + number / 2, y + line, kCentered, words, o, std::to_string(place), number - 2);
            float room = p.w - number - 4;
            if (st.gap_ms > 0) {
                char b[24];
                std::snprintf(b, sizeof b, "+%.3f", double(st.gap_ms) / 1000);
                mod_line(names, x + p.w - 4, y + line, kEndsAtPen, words, o, b, gap_room);
                room -= std::min(mod_text_width(p.font, p.size, names, b), gap_room) + 6;
            }
            if (room > 0) mod_line(names, x + number, y + line, 0, words, o, st.name, room);
            y += h;
        }
    }
    void draw_mod(const HudState& s) {
        using Kind = race::HudPart::Kind;
        using Option = race::HudPart::Option;
        using Side = race::HudPart::Side;
        using Edge = race::HudPart::Edge;
        using Align = race::HudPart::Align;
        const race::HudValues v = mod_values(s);
        const float o = s.opacity;
        const bool mirror = s.driver_view || !s.touch_controls.empty(), blinked_out = std::fmod(s.time, 0.5) >= 0.25;
        for (const race::HudPart& given : mod_layout.parts) {
            const bool on = given.option == Option::Position ? s.show_position
                            : given.option == Option::Lap    ? s.show_lap && !s.no_lap
                            : given.option == Option::Time   ? s.show_time
                            : given.option == Option::Meter  ? s.show_meter
                            : given.option == Option::Map    ? s.show_map
                                                             : true;
            if (!on || (given.blink && blinked_out) || !given.shown(v)) continue;
            std::optional<race::HudPart> moved; // (only a part with another place under the mirror is copied)
            if (mirror && given.y_under_mirror) moved = given, moved->y = *given.y_under_mirror;
            const race::HudPart& p = moved ? *moved : given;
            const EdgeScope edge(p.edge == Edge::Top ? -1.0f : p.edge == Edge::Bottom ? 1.0f : p.edge == Edge::Middle ? 0.0f : p.y < 240 ? -1.0f : 1.0f);
            // The part's box, tied to its side of the screen (and there clear of the touch controls, as the disc's own parts are).
            const bool round = p.kind == Kind::Needle || p.kind == Kind::Arc || p.kind == Kind::Scale;
            float w = p.w, h = p.h, left = p.x;
            if (p.kind == Kind::Picture)
                if (const Picture& pic = mod_pictures[p.picture]; w <= 0 || h <= 0) w = w > 0 ? w : pic.w, h = h > 0 ? h : pic.h;
            std::string words;
            FontSpec f;
            if (p.kind == Kind::Text) {
                words = mod_words(s, v, p);
                if (words.empty()) continue;
                f = mod_font(p.font, p.size);
                w = mod_text_width(p.font, p.size, f, words);
                if (p.w > 0) w = std::min(w, p.w);
                left = p.align == Align::Center ? p.x - w / 2 : p.align == Align::Right ? p.x - w : p.x;
            } else if (round) {
                const float reach = p.kind == Kind::Needle ? p.length : p.radius;
                left = p.x - reach, w = h = reach * 2;
            }
            const u8 anchor = p.side == Side::Left ? 4 : p.side == Side::Right ? 12 : 0;
            const DisplayPlace place{0, int(std::floor(left)), int(p.y), std::max(1, int(w)), std::max(1, int(h)), anchor, 0};
            if (p.kind == Kind::Tires) {
                draw_tires(s, place);
                continue;
            }
            const float dx = race::place_rect(place, w, h, true).x - float(place.x), x = p.x + dx;
            switch (p.kind) {
            case Kind::Box: mod_box({x, p.y, w, h}, mod_color(p.color, o)); break;
            case Kind::Picture:
                if (const Picture& pic = mod_pictures[p.picture]; pic.texture) mod_box({x, p.y, w, h}, mod_color(p.color, o), pic.texture);
                break;
            case Kind::Text:
                mod_line(f, x, p.y, p.align == Align::Center ? kCentered : p.align == Align::Right ? kEndsAtPen : 0, p.color, o, words, p.w, p.shadow,
                         mod_use_eurostile ? mod_font_px(p.font, p.size) : 0.0f, p.font == "ui");
                break;
            case Kind::Bar: mod_bar(p, {x, p.y, w, h}, v, o); break;
            case Kind::Needle: mod_needle(p, x, v, o); break;
            case Kind::Arc: {
                const float lo = p.min.of(v), hi = p.max.of(v), lit = race::hud_share(p.value.of(v), lo, hi);
                const float red = p.red_from ? race::hud_share(p.red_from->of(v), lo, hi) : 2.0f;
                mod_ring(p, x, lit, 1, mod_color(p.back, o));
                mod_ring(p, x, 0, std::min(lit, red), mod_color(p.color, o));
                mod_ring(p, x, red, lit, mod_color(p.red, o));
                break;
            }
            case Kind::Scale: mod_scale(p, x, v, o); break;
            case Kind::Map: {
                const DisplayRect box{x, p.y, w, h};
                draw_map(s, &box);
                break;
            }
            case Kind::Leaderboard: mod_leaderboard(p, x, p.y, s); break;
            case Kind::Tires: break;
            }
        }
        // Anti-aliased SDF borderless 360-degree proximity radar replacing the old G-meter slot (r=36, right of TURBO).
        if (mod_use_eurostile && s.show_meter && !s.cars.empty()) {
            const EdgeScope bottom(1);
            const float rad = 36.0f, range_m = 32.0f;
            const DisplayPlace radar_place{0, 544, 406, 72, 72, 0, 0};
            const float dx_shift = race::place_rect(radar_place, 72, 72, true).x - 544.0f;
            const float cx = 580.0f + dx_shift, cy = 442.0f;
            const float asc = rad / 20.0f;
            const auto beacon_pulse = [](double now, double period, float rise, float hold, float fall) {
                const float t = float(std::fmod(std::max(0.0, now), period));
                if (t < rise) return std::min(1.0f, t / std::max(1e-4f, rise));
                if (t < rise + hold) return 1.0f;
                return std::max(0.0f, 1.0f - (t - rise - hold) / std::max(1e-4f, fall));
            };
            const auto draw_arrow_glow = [&](float ax, float ay, float sz, float ang_rad, float red, float green, float blue, float strength) {
                if (strength <= 0.01f) return;
                const float ca = std::cos(ang_rad), sa = std::sin(ang_rad);
                const auto rot = [&](float px, float py) { return SDL_FPoint{ax + px * ca - py * sa, ay + px * sa + py * ca}; };
                // 3-layer bright embossed glow shells hugging the exact arrow silhouette.
                static constexpr float kScales[3] = {2.18f, 1.72f, 1.36f};
                static constexpr float kAlphas[3] = {0.20f, 0.38f, 0.64f};
                std::vector<SDL_Vertex> gv;
                gv.reserve(18);
                for (int layer = 0; layer < 3; ++layer) {
                    const float gsz = sz * kScales[layer];
                    const SDL_FColor c{red, green, blue, std::clamp(kAlphas[layer] * strength * o, 0.0f, 1.0f)};
                    const SDL_FPoint tip = rot(0.0f, -gsz);
                    const SDL_FPoint bl = rot(-gsz * 0.60f, gsz * 0.72f);
                    const SDL_FPoint br = rot(gsz * 0.60f, gsz * 0.72f);
                    const SDL_FPoint mid = rot(0.0f, gsz * 0.42f);
                    gv.insert(gv.end(), {
                        {to_ui(tip.x, tip.y), c, {0, 0}}, {to_ui(mid.x, mid.y), c, {0, 0}}, {to_ui(bl.x, bl.y), c, {0, 0}},
                        {to_ui(tip.x, tip.y), c, {0, 0}}, {to_ui(br.x, br.y), c, {0, 0}}, {to_ui(mid.x, mid.y), c, {0, 0}},
                    });
                }
                triangles(gv);
            };
            const auto draw_faceted_arrow = [&](float ax, float ay, float sz, float ang_rad, const SDL_FColor& left_c, const SDL_FColor& right_c,
                                                float fade) {
                const float ca = std::cos(ang_rad), sa = std::sin(ang_rad);
                const auto rot = [&](float px, float py) { return SDL_FPoint{ax + px * ca - py * sa, ay + px * sa + py * ca}; };
                const SDL_FPoint tip = rot(0.0f, -sz);
                const SDL_FPoint bl = rot(-sz * 0.56f, sz * 0.72f);
                const SDL_FPoint br = rot(sz * 0.56f, sz * 0.72f);
                const SDL_FPoint mid = rot(0.0f, sz * 0.42f);
                // Soft dark drop shadow (no outer white border).
                const SDL_FColor sh{0.0f, 0.0f, 0.0f, 0.48f * o * fade};
                const auto sh_pt = [](const SDL_FPoint& p) { return to_ui(p.x + 0.7f, p.y + 0.8f); };
                std::vector<SDL_Vertex> sv = {
                    {sh_pt(tip), sh, {0, 0}}, {sh_pt(br), sh, {0, 0}}, {sh_pt(mid), sh, {0, 0}},
                    {sh_pt(tip), sh, {0, 0}}, {sh_pt(mid), sh, {0, 0}}, {sh_pt(bl), sh, {0, 0}},
                };
                triangles(sv);
                // Two-tone 3D faceted triangles.
                const SDL_FColor lc{left_c.r, left_c.g, left_c.b, left_c.a * fade};
                const SDL_FColor rc{right_c.r, right_c.g, right_c.b, right_c.a * fade};
                std::vector<SDL_Vertex> fv = {
                    {to_ui(tip.x, tip.y), lc, {0, 0}}, {to_ui(mid.x, mid.y), lc, {0, 0}}, {to_ui(bl.x, bl.y), lc, {0, 0}},
                    {to_ui(tip.x, tip.y), rc, {0, 0}}, {to_ui(br.x, br.y), rc, {0, 0}}, {to_ui(mid.x, mid.y), rc, {0, 0}},
                };
                triangles(fv);
            };
            // Single quad draw of the crisp 256x256 SDF radar (subtle radial fade bg + AA rings + 4-edge gradient crosshair).
            if (radar_tex) mod_box({cx - rad, cy - rad, rad * 2.0f, rad * 2.0f}, {1.0f, 1.0f, 1.0f, o}, radar_tex);
            // Opponent arrows rotated into player's local frame (forward = up, right = right).
            const HudState::Dot& me = s.cars[0];
            float f_len = std::hypot(me.fx, me.fz);
            const float mfx = f_len > 1e-4f ? me.fx / f_len : 0.0f, mfz = f_len > 1e-4f ? me.fz / f_len : 1.0f;
            float r_len = std::hypot(me.rx, me.rz);
            const float mrx = r_len > 1e-4f ? me.rx / r_len : -mfz, mrz = r_len > 1e-4f ? me.rz / r_len : mfx;
            for (size_t i = 1; i < s.cars.size(); ++i) {
                const HudState::Dot& c = s.cars[i];
                const float wx = c.x - me.x, wz = c.z - me.z;
                const float fwd = wx * mfx + wz * mfz;
                const float rgt = wx * mrx + wz * mrz;
                const float dist = std::hypot(fwd, rgt);
                if (dist > range_m) continue;
                const float edge_fade = dist > 25.0f ? std::clamp((range_m - dist) / (range_m - 25.0f), 0.0f, 1.0f) : 1.0f;
                const float px = cx + (rgt / range_m) * (rad * 0.88f);
                const float py = cy - (fwd / range_m) * (rad * 0.88f);
                const float cfwd = c.fx * mfx + c.fz * mfz;
                const float crgt = c.fx * mrx + c.fz * mrz;
                const float ang = std::atan2(crgt, cfwd);
                if (dist < 4.5f) {
                    // Urgent blind-spot proximity: fast bright map-style red embossed arrow glow.
                    const float pulse = beacon_pulse(s.time, 0.42, 0.08f, 0.10f, 0.22f);
                    draw_arrow_glow(px, py, 3.6f * asc, ang, 1.0f, 64.0f / 255.0f, 74.0f / 255.0f, (0.32f + 0.68f * pulse) * edge_fade);
                    draw_faceted_arrow(px, py, 3.6f * asc, ang, {1.0f, 108.0f / 255.0f, 114.0f / 255.0f, o},
                                       {210.0f / 255.0f, 36.0f / 255.0f, 44.0f / 255.0f, o}, edge_fade);
                } else if (dist < 9.0f) {
                    // Close proximity: medium bright map-style amber embossed arrow glow.
                    const float pulse = beacon_pulse(s.time, 0.65, 0.10f, 0.14f, 0.30f);
                    draw_arrow_glow(px, py, 3.5f * asc, ang, 1.0f, 198.0f / 255.0f, 82.0f / 255.0f, (0.28f + 0.72f * pulse) * edge_fade);
                    draw_faceted_arrow(px, py, 3.5f * asc, ang, {1.0f, 214.0f / 255.0f, 110.0f / 255.0f, o},
                                       {218.0f / 255.0f, 146.0f / 255.0f, 32.0f / 255.0f, o}, edge_fade);
                } else {
                    draw_faceted_arrow(px, py, 3.2f * asc, ang, {118.0f / 255.0f, 198.0f / 255.0f, 1.0f, o},
                                       {42.0f / 255.0f, 122.0f / 255.0f, 210.0f / 255.0f, o}, edge_fade);
                }
            }
            // Player arrow (bright 3D crimson red pointing UP at center) with brighter slow map-style embossed glow blink.
            {
                const float me_pulse = beacon_pulse(s.time, 1.0, 0.14f, 0.16f, 0.45f);
                draw_arrow_glow(cx, cy, 3.8f * asc, 0.0f, 1.0f, 84.0f / 255.0f, 90.0f / 255.0f, 0.30f + 0.70f * me_pulse);
            }
            draw_faceted_arrow(cx, cy, 3.8f * asc, 0.0f, {242.0f / 255.0f, 72.0f / 255.0f, 76.0f / 255.0f, o},
                               {178.0f / 255.0f, 22.0f / 255.0f, 28.0f / 255.0f, o}, 1.0f);
        }
        // The race's own words (the count, FINISH, section times, penalties, the wrong way, refuelling) are the game's in every HUD.
        {
            const EdgeScope middle(0);
            draw_words(s);
        }
        draw_refuel(s);
        const EdgeScope bottom(1);
        draw_status(s, 320, s.driver_view ? 330.0f : 378.0f);
    }
};

RaceHud::RaceHud(App& app, ByteSpan gtcm) : impl_(std::make_unique<Impl>()) {
    Impl& m = *impl_;
    m.r = app.renderer();
    m.vfs = app.vfs();
    try {
        // The system font and the double-byte font by the program's region (0x108CB8, 0x108D80): Korea's kr_system.fnt and
        // kr_race.kf; every Prologue's system.fnt (its movies' sw_16, sw_20: the name entry's letters).
        m.prologue = app.disc()->info().game == Game::Prologue;
        const std::string region = app.disc()->info().region;
        if (const std::optional<Bytes> file = app.vfs()->read(menu::system_font_path(region, m.prologue))) {
            m.fonts = menu::read_fonts(*file);
            m.spacing = menu::read_font_spacing(*file);
        }
        if (const std::string path = menu::race_kanji_font_path(region, app.disc()->info().specii); !path.empty())
            if (const std::optional<Bytes> file = app.vfs()->read(path); file && menu::KanjiFont::is_font(*file)) {
                m.kanji = menu::KanjiFont::parse(*file);
                m.kanji_cells = std::make_unique<KanjiCells>(m.r);
            }
        for (const gt3r::text::LatinFont& f : m.fonts.fonts) m.font_by_name.emplace(f.name, &f);
        if (const std::optional<Bytes> file = app.vfs()->read("font/menu.fnt")) {
            m.menu_fonts = menu::read_fonts(*file);
            for (const auto& [name, sp] : menu::read_font_spacing(*file)) m.spacing.emplace(name, sp);
        }
        for (const gt3r::text::LatinFont& f : m.menu_fonts.fonts) m.font_by_name.emplace(f.name, &f);
        if (const std::optional<Bytes> file = m.prologue ? app.vfs()->read("font/race.fnt") : std::nullopt) {
            m.race_fonts = menu::read_fonts(*file);
            for (const auto& [name, sp] : menu::read_font_spacing(*file)) m.spacing.emplace(name, sp);
        }
        for (const gt3r::text::LatinFont& f : m.race_fonts.fonts) m.font_by_name.emplace(f.name, &f);
        // The region's pack: the disc's own region first.
        const DiscInfo& info = app.disc()->info();
        m.mph = info.region == "us" || info.region == "uk";
        std::vector<std::string> regions{info.language, "US", "GB", "JP"};
        for (const std::string& region : regions) {
            if (std::optional<Bytes> file = app.vfs()->read("race_display/gt4/" + region + "/display.gpb"); file && menu::ImagePack::is_pack(*file)) {
                m.pack_file = std::move(*file);
                m.pack.emplace(menu::ImagePack::parse(m.pack_file));
                m.language = region;
                break;
            }
        }
        // The race's words in the game's language, as its menus' (0x3AEA30: "rtext/race%s.rt2" of the language 0x624978 names,
        // 0x48EDA0): Japan's raceJP.rt2, Korea's raceKR.rt2.
        for (const std::string& region : regions)
            if (const std::optional<Bytes> file = app.vfs()->read("rtext/race" + region + ".rt2"); file && menu::TextTable::is_table(*file)) {
                m.words.emplace(menu::TextTable::parse(*file));
                break;
            }
        // The elements' places and the dials' faces are tables of the game's program.
        const std::shared_ptr<const gt3r::CoreImage> image = app.disc()->program_image();
        const gt3r::CoreImage& core = *image;
        const bool specii = app.disc()->info().specii;
        m.layout = race::read_single_race_layout(core.program, core.load_address, specii);
        m.mode1 = race::read_mode1_layout(core.program, core.load_address, specii);
        m.total = race::read_total_race_layout(core.program, core.load_address, specii);
        for (int k = 0; k < 2; ++k) m.split[k] = race::read_split_layout(core.program, core.load_address, k == 1, specii);
        if (const auto colors = menu::find_button_colors(core.program)) m.button_colors = *colors;
        m.rev_faces = race::read_rev_faces(core.program, core.load_address, specii);
        for (int k = 0; k < 2; ++k) m.speed_faces_by[k] = race::read_speed_faces(core.program, core.load_address, k == 1);
        m.speed_faces = m.speed_faces_by[m.mph ? 1 : 0];
        m.map = race::CourseMap::parse(gtcm);
        if (m.map.valid()) m.map_texture = m.make_texture(m.map.shown.width ? m.map.shown : m.map.image);
    } catch (const std::exception& e) {
        LOG_WARN("Race display: %s", e.what());
        m.layout = {};
    }
    if (!ready() && app.disc()->info().game != Game::Prologue) LOG_WARN("Race display: the disc's program or files are not the ones its places were read from; a plain read-out is shown");
}

void RaceHud::set_language(App& app, const std::string& language) {
    Impl& m = *impl_;
    if (language.empty() || language == m.language || !app.vfs()) return;
    std::optional<Bytes> file = app.vfs()->read("race_display/gt4/" + language + "/display.gpb");
    if (!file || !menu::ImagePack::is_pack(*file)) return;
    for (auto& [name, p] : m.pictures)
        if (p.texture) SDL_DestroyTexture(p.texture);
    m.pictures.clear();
    if (m.monitor_picture.texture) SDL_DestroyTexture(m.monitor_picture.texture);
    m.monitor_picture = {}, m.monitor = {}, m.monitor_read = false;
    m.pack.reset();
    m.pack_file = std::move(*file);
    m.pack.emplace(menu::ImagePack::parse(m.pack_file));
    m.language = language;
    if (const std::optional<Bytes> t = app.vfs()->read("rtext/race" + language + ".rt2"); t && menu::TextTable::is_table(*t)) m.words.emplace(menu::TextTable::parse(*t));
}

void RaceHud::use_mod_hud(const race::ModHud* hud, u32 generation) {
    Impl& m = *impl_;
    if (hud ? m.mod_id == hud->id && m.mod_generation == generation : m.mod_id.empty()) return;
    m.drop_mod_hud();
    if (!hud) return;
    m.mod_id = hud->id, m.mod_generation = generation, m.mod_layout = hud->layout;
    for (const race::HudPart& p : m.mod_layout.parts) {
        if (p.picture.empty() || m.mod_pictures.contains(p.picture)) continue;
        Impl::Picture& pic = m.mod_pictures[p.picture];
        try {
            const std::optional<Bytes> file = gt3r::read_mod_folder_file(hud->folder, p.picture);
            if (!file) throw FormatError("it is not there");
            const gt3r::PngImage img = gt3r::decode_png(*file, race::kHudPictureSide, race::kHudPicturePixels);
            pic.texture = SDL_CreateTexture(m.r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, int(img.width), int(img.height));
            if (!pic.texture) throw FormatError(SDL_GetError());
            SDL_UpdateTexture(pic.texture, nullptr, img.rgba.data(), int(img.width * 4));
            SDL_SetTextureBlendMode(pic.texture, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(pic.texture, SDL_SCALEMODE_LINEAR);
            pic.w = float(img.width), pic.h = float(img.height);
        } catch (const std::exception& e) {
            LOG_WARN("HUD %s: picture %s: %s", hud->id.c_str(), p.picture.c_str(), e.what());
        }
    }
    LOG_INFO("Race display: the HUD %s (%zu parts, %zu pictures)", hud->id.c_str(), m.mod_layout.parts.size(), m.mod_pictures.size());
}

void RaceHud::use_gt7_sucks_hud() {
    static constexpr const char* kBuiltinId = "__builtin__/gt7sucks";
    Impl& m = *impl_;
    if (m.mod_id == kBuiltinId) return;
    m.drop_mod_hud();
    std::vector<std::string> warnings;
    std::string error;
    const std::string_view ini(hud_gt7sucks_assets::kLayoutIni, hud_gt7sucks_assets::kLayoutIniSize);
    std::optional<race::HudLayout> layout = race::parse_hud(ini, warnings, error);
    if (!layout) {
        LOG_WARN("Race display: built-in GT7 Sucks HUD failed to parse: %s", error.c_str());
        return;
    }
    for (const std::string& w : warnings) LOG_WARN("GT7 Sucks HUD: %s", w.c_str());
    m.mod_id = kBuiltinId;
    m.mod_generation = 0;
    m.mod_layout = std::move(*layout);
    for (const hud_gt7sucks_assets::PictureBlob& blob : hud_gt7sucks_assets::pictures()) {
        Impl::Picture& pic = m.mod_pictures[blob.name];
        try {
            const gt3r::PngImage img = gt3r::decode_png(ByteSpan{blob.data, blob.size}, race::kHudPictureSide, race::kHudPicturePixels);
            pic.texture = SDL_CreateTexture(m.r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, int(img.width), int(img.height));
            if (!pic.texture) throw FormatError(SDL_GetError());
            SDL_UpdateTexture(pic.texture, nullptr, img.rgba.data(), int(img.width * 4));
            SDL_SetTextureBlendMode(pic.texture, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(pic.texture, SDL_SCALEMODE_LINEAR);
            pic.w = float(img.width), pic.h = float(img.height);
        } catch (const std::exception& e) {
            LOG_WARN("GT7 Sucks HUD: picture %s: %s", blob.name, e.what());
        }
    }
    m.mod_use_eurostile = m.eurostile_font.init(m.r, hud_gt7sucks_assets::kFontEurostile, hud_gt7sucks_assets::kFontEurostileSize);
    const bool ui_ok = m.ui_font.init(m.r, hud_gt7sucks_assets::kFontUi, hud_gt7sucks_assets::kFontUiSize);
    m.radar_tex = m.make_radar_sdf_texture();
    LOG_INFO("Race display: built-in GT7 Sucks HUD (%zu parts, %zu pictures, eurostile=%s, ui_font=%s)", m.mod_layout.parts.size(), m.mod_pictures.size(),
             m.mod_use_eurostile ? "on" : "fallback", ui_ok ? "on" : "fallback");
}

RaceHud::~RaceHud() {
    impl_->drop_mod_hud();
    for (auto& [name, p] : impl_->pictures)
        if (p.texture) SDL_DestroyTexture(p.texture);
    for (auto& [key, t] : impl_->atlases)
        if (t) SDL_DestroyTexture(t);
    if (impl_->map_texture) SDL_DestroyTexture(impl_->map_texture);
    if (impl_->course_logo.texture) SDL_DestroyTexture(impl_->course_logo.texture);
    if (impl_->monitor_picture.texture) SDL_DestroyTexture(impl_->monitor_picture.texture);
    for (auto& [key, t] : impl_->movie_textures)
        if (t) SDL_DestroyTexture(t);
    for (auto& [key, t] : impl_->gradient_textures)
        if (t) SDL_DestroyTexture(t);
}

void RaceHud::set_course_logo(ByteSpan set) {
    Impl& m = *impl_;
    if (m.course_logo.texture) SDL_DestroyTexture(m.course_logo.texture), m.course_logo = {};
    try {
        if (!gt3r::Tex1::is_tex1(set)) return;
        const gt3r::Tex1 tex = gt3r::Tex1::parse(set);
        if (tex.textures.empty()) return;
        gt3r::GsMemory gs;
        tex.upload(set, gs);
        auto replacement = gt3r::texture_pack::pcsx2_ui_picture(tex, gs, 0);
        set_course_logo(replacement ? *replacement : tex.decode(gs, 0));
    } catch (const std::exception& e) {
        LOG_WARN("Race display: the course's logo: %s", e.what());
    }
}

void RaceHud::set_course_logo(const gt3r::Tex1::Image& img) {
    Impl& m = *impl_;
    if (m.course_logo.texture) SDL_DestroyTexture(m.course_logo.texture), m.course_logo = {};
    m.course_logo.texture = m.make_texture(img);
    m.course_logo.w = float(img.layout_width()), m.course_logo.h = float(img.layout_height());
}

SDL_FRect RaceHud::canvas(float edge) {
    const EdgeScope at(edge);
    return to_ui(DisplayRect{0, 0, 640, 480});
}

bool RaceHud::point_movie(const App& app, race::StrobePlayer& player, bool mouse) {
    using Kind = gt3r::PointerInput::Action::Kind;
    const SDL_FRect c = canvas();
    if (c.w <= 0 || c.h <= 0) return false;
    bool tapped = false;
    for (const gt3r::PointerInput::Action& a : app.pointer()) {
        if (a.kind != Kind::Hover && a.kind != Kind::Click) continue;
        if (!mouse && !a.finger) continue;
        const bool tap = a.kind == Kind::Click;
        if (player.point((a.x - c.x) * 640.0f / c.w, (a.y - c.y) * 480.0f / c.h, tap) && tap) tapped = true;
    }
    return tapped;
}

bool RaceHud::movie_button_at(const race::StrobePlayer& player, float x, float y) {
    const SDL_FRect c = canvas();
    return c.w > 0 && c.h > 0 && player.button_under((x - c.x) * 640.0f / c.w, (y - c.y) * 480.0f / c.h);
}

bool RaceHud::event_line_at(const HudState& s, float& x, float& y) const {
    if (s.split) return false;
    // A replay with its display off, or not yet shown, draws no event line (draw): its gap's car picture goes with it.
    if (s.replay && (!s.replay_display || s.replay_shown <= 0)) return false;
    const race::DisplayLayout& l = s.bspec && !s.replay && impl_->mode1.valid() ? impl_->mode1 : s.total_display && impl_->total.valid() ? impl_->total : impl_->layout;
    const DisplayPlace* p = l.find(element::kEventLine);
    if (!p) return false;
    x = race::place_x(*p, true), y = float(p->y);
    return true;
}

void RaceHud::draw_movie(const race::StrobeMovie& movie, const race::StrobePlayer& player, std::vector<MovieExternal>* externals,
                         const std::function<void(std::span<const MovieExternal>)>& on_externals) {
    Impl& m = *impl_;
    // A colour of the movie (0xAABBGGRR) through a draw's colour change. A shape without a picture is drawn in its
    // colour as the GS takes a vertex colour (RGB 0xFF full, alpha 0x80 opaque: the Race Monitor's lit row
    // 0x800099FF is orange, its 0x1A grey cells 0x1A); a picture is modulated by it (0x80 a full channel).
    auto colour = [](u32 c, const race::StrobePlayer::Draw& d, bool textured = false) {
        SDL_FColor o;
        float ch[4];
        for (int j = 0; j < 4; ++j)
            ch[j] = std::clamp(float((c >> (8 * j)) & 0xFF) / (j < 3 && !textured ? 255.0f : 128.0f) * d.mul[j] + d.add[j], 0.0f, 1.0f);
        o.r = ch[0], o.g = ch[1], o.b = ch[2], o.a = ch[3];
        return o;
    };
    // A gradient (fill kind 1) as a ramp along the fill matrix's u, 256 texels for 0 .. 1, held at its ends: each texel the
    // first pair of stops that holds its place, the colour between them (0xAABBGGRR, alpha 0x80 full); past the last stop
    // the last texel. (❓ The program's ramp is not read: judged by the Race Monitor's pace-up mark, stops red 0, yellow
    // 0.314, red 1 and then blue and magenta also at 1, which the original draws red to yellow and back,
    // 21-gtmode-deep bspec_race_monitor_show_map.png.)
    auto ramp = [&](size_t i) -> SDL_Texture* {
        SDL_Texture*& t = m.gradient_textures[{&movie, i}];
        if (t) return t;
        const auto& st = movie.gradients[i].stops;
        gt3r::Tex1::Image img;
        img.width = 256, img.height = 1;
        img.rgba.assign(256, 0);
        for (size_t k = 0; k < 256; ++k) {
            const float at = std::clamp(float(k) / 255.0f, st.front().first, std::max(st.front().first, st.back().first));
            u32 c = st.front().second;
            for (size_t j = 0; j + 1 < st.size(); ++j)
                if (at >= st[j].first && at <= st[j + 1].first) {
                    const float f = st[j + 1].first > st[j].first ? (at - st[j].first) / (st[j + 1].first - st[j].first) : 0;
                    c = 0;
                    for (int b = 0; b < 4; ++b) {
                        const float lo = float((st[j].second >> (8 * b)) & 0xFF), hi = float((st[j + 1].second >> (8 * b)) & 0xFF);
                        c |= u32(std::lround(lo + (hi - lo) * f)) << (8 * b);
                    }
                    break;
                }
            const u32 a = std::min<u32>(255, ((c >> 24) & 0xFF) * 255 / 128);
            img.rgba[k] = (c & 0x00FFFFFFu) | a << 24;
        }
        t = m.make_texture(img);
        return t;
    };
    auto texture = [&](size_t i) -> SDL_Texture* {
        SDL_Texture*& t = m.movie_textures[{&movie, i}];
        if (t) return t;
        try {
            const ByteSpan set = movie.texture_set(i);
            if (!gt3r::Tex1::is_tex1(set)) return nullptr;
            const gt3r::Tex1 tex = gt3r::Tex1::parse(set);
            if (tex.textures.empty()) return nullptr;
            gt3r::GsMemory gs;
            tex.upload(set, gs);
            auto replacement = gt3r::texture_pack::pcsx2_ui_picture(tex, gs, 0);
            gt3r::Tex1::Image img = replacement ? std::move(*replacement) : tex.decode(gs, 0);
            const float squeeze = shape::squeeze_of(img); // (before the padding below)
            // The fill matrices map the movie's size of the picture (a power of two: 128 x 64); the set's
            // texture is the picture's own size (99 x 34) at its top left. (A texture pack's picture: both
            // at its scale.)
            if (i < movie.textures.size()) {
                const double kx = double(img.width) / img.layout_width(), ky = double(img.height) / img.layout_height();
                const u32 w = u32(std::lround(movie.textures[i].width * kx)), h = u32(std::lround(movie.textures[i].height * ky));
                if (w > 0 && h > 0 && w <= 8192 && h <= 8192 && (w != img.width || h != img.height)) {
                    gt3r::Tex1::Image out;
                    out.width = w, out.height = h;
                    out.rgba.assign(size_t(w) * h, 0);
                    for (u32 y = 0; y < std::min(h, img.height); ++y)
                        std::copy_n(img.rgba.begin() + ptrdiff_t(size_t(y) * img.width), std::min(w, img.width), out.rgba.begin() + ptrdiff_t(size_t(y) * w));
                    img = std::move(out);
                }
            }
            t = m.make_texture(img);
            shape::mark(t, squeeze);
        } catch (const std::exception& e) {
            LOG_WARN("Race movie: picture %zu: %s", i, e.what());
        }
        return t;
    };
    const std::vector<race::StrobePlayer::Draw> draws = player.draw_list();
    size_t last_external = draws.size();
    if (on_externals)
        for (size_t i = 0; i < draws.size(); ++i)
            if (!draws[i].external.empty()) last_external = i;
    std::vector<MovieExternal> collected;
    for (size_t i = 0; i < draws.size(); ++i) {
        const race::StrobePlayer::Draw& d = draws[i];
        if (!d.external.empty()) {
            MovieExternal ext{d.external, d.m[4], d.m[5], std::hypot(d.m[0], d.m[1]), std::clamp(d.mul[3], 0.0f, 1.0f)};
            if (externals) externals->push_back(ext);
            if (on_externals) {
                collected.push_back(std::move(ext));
                if (i == last_external) on_externals(collected);
            }
            continue;
        }
        // A mask's box (a track of a clip depth): what is drawn only inside it.
        struct ClipScope {
            SDL_Renderer* r;
            bool on;
            ClipScope(SDL_Renderer* renderer, const race::StrobePlayer::Draw& d, const std::function<SDL_FPoint(float, float)>& ui) : r(renderer), on(d.clipped) {
                if (!on) return;
                const SDL_FPoint a = ui(d.clip[0], d.clip[1]), b = ui(d.clip[2], d.clip[3]);
                const SDL_Rect box{int(std::floor(std::min(a.x, b.x))), int(std::floor(std::min(a.y, b.y))),
                                   std::max(0, int(std::ceil(std::abs(b.x - a.x)))), std::max(0, int(std::ceil(std::abs(b.y - a.y))))};
                SDL_SetRenderClipRect(r, &box);
            }
            ~ClipScope() {
                if (on) SDL_SetRenderClipRect(r, nullptr);
            }
        } clip_scope(m.r, d, [](float x, float y) { return to_ui(x, y); });
        if (d.group && !d.group->triangles.empty() && d.group->fill < movie.fills.size()) {
            const race::StrobeMovie::Fill& fill = movie.fills[d.group->fill];
            const std::array<float, 16>* mat = fill.value < movie.matrices.size() ? &movie.matrices[fill.value] : nullptr;
            SDL_Texture* tex = fill.kind == 4 ? texture(fill.index) : nullptr;
            const race::StrobeMovie::Gradient* grad = fill.kind == 1 && fill.index < movie.gradients.size() ? &movie.gradients[fill.index] : nullptr;
            if (grad && !grad->stops.empty()) tex = ramp(fill.index);
            std::vector<SDL_Vertex> v;
            v.reserve(d.group->triangles.size());
            // (Prologue's movies: a shape across the whole 640 covers a wide picture too, as its 4:3 one.)
            // (And on a picture wider than 16:9 a shape across all of a 16:9 one.)
            const float side = game_area::side();
            const bool prologue = m.prologue, wider = side > 107.0f;
            const float from = prologue ? 0.5f : -106.0f, to = 640.0f - from;
            float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
            for (const race::StrobeMovie::Point& p : d.group->triangles) {
                const float x = d.m[0] * p.x + d.m[2] * p.y + d.m[4], y = d.m[1] * p.x + d.m[3] * p.y + d.m[5];
                x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            }
            const bool across = (prologue || wider) && x0 <= from && x1 >= to;
            // (On a picture narrower than 4:3 a shape down the whole 480 covers it from its top to its bottom.)
            const float top = game_area::top();
            const bool down = top > 0 && y0 <= 0.5f && y1 >= 479.5f;
            // (A shape over the whole 640 x 480 covers the whole picture: the results page's fade to black, the Race Monitor's background.)
            const bool whole = x0 <= 0.5f && x1 >= 639.5f && y0 <= 0.5f && y1 >= 479.5f;
            for (const race::StrobeMovie::Point& p : d.group->triangles) {
                SDL_Vertex x{};
                float px = d.m[0] * p.x + d.m[2] * p.y + d.m[4], py = d.m[1] * p.x + d.m[3] * p.y + d.m[5];
                if (whole) px = px <= 0.5f ? std::min(px, -side - 0.5f) : px >= 639.5f ? std::max(px, 640.5f + side) : px;
                else if (across) px = px <= from ? std::min(px, -side - 0.5f) : px >= to ? std::max(px, 640.5f + side) : px;
                if (down) py = py <= 0.5f ? std::min(py, -top - 0.5f) : py >= 479.5f ? std::max(py, 480.5f + top) : py;
                x.position = to_ui(px, py);
                const float u = mat ? p.x * (*mat)[0] + p.y * (*mat)[4] + (*mat)[12] : 0, w = mat ? p.x * (*mat)[1] + p.y * (*mat)[5] + (*mat)[13] : 0;
                x.tex_coord = {u, w};
                if (fill.kind == 0) x.color = colour(fill.value, d);
                else x.color = colour(0x80808080u, d, true); // (a picture's or a gradient's ramp's texel, through the colour change)
                v.push_back(x);
            }
            if (grad && tex) SDL_SetRenderTextureAddressMode(m.r, SDL_TEXTURE_ADDRESS_CLAMP, SDL_TEXTURE_ADDRESS_CLAMP);
            // (A shape keeps the outline the movie gives it, under Stretch images to 16:9 too: a picture drawn narrow
            // fills it as any other, so the pause rows' plates stay inside their panel: picture_shape.h.)
            SDL_RenderGeometry(m.r, tex, v.data(), int(v.size()), nullptr, 0);
            if (grad && tex) SDL_SetRenderTextureAddressMode(m.r, SDL_TEXTURE_ADDRESS_AUTO, SDL_TEXTURE_ADDRESS_AUTO);
        } else if (d.text && !d.words.empty()) {
            const race::StrobeMovie::TextField& t = *d.text;
            // The font string: "hm_16#1*80,80": a name, its palette (1 the plain glyphs, the movies' default:
            // their colour is the field's), its scale in percent across and down.
            const std::string spec = size_t(t.font) < movie.fonts.size() ? movie.fonts[size_t(t.font)] : std::string("hm_16");
            const size_t star = spec.find('*'), hash = spec.find('#');
            const int variant = hash != std::string::npos && hash < star ? std::atoi(spec.c_str() + hash + 1) : 1;
            Impl::FontSpec f = m.font(spec.substr(0, std::min(star, hash)).c_str(), 100, variant);
            if (star != std::string::npos) {
                const std::string sizes = spec.substr(star + 1);
                const size_t comma = sizes.find(',');
                f.sx = float(std::atof(sizes.c_str())) / 100.0f;
                f.sy = comma == std::string::npos ? f.sx : float(std::atof(sizes.c_str() + comma + 1)) / 100.0f;
            }
            // A font the disc does not have (racephoto.strb's camera numbers ask for "Futura CondensedBoldOblique"): the text
            // object's own font (0x490420 keeps its +0x10 then; ❓ which: the movies' bold one here 🔎).
            if (!f.font && star == std::string::npos && hash == std::string::npos) f = m.font("hb_24", 100, variant);
            if (!f.font) continue;
            // GT4's own text layout (menu/text_layout.h) at the glyphs' own pixel size: only the font
            // string's percentages and the instance's scale (the field's height does not scale the
            // glyphs). The field's box as the program gives it to its text renderer (race::text_field_box: no
            // margin, whole units); Flash's alignment 0 left, 1 right, 2 center, the first line's baseline the
            // font's ascent below the box's top.
            const float sx = std::hypot(d.m[0], d.m[1]), sy = std::hypot(d.m[2], d.m[3]);
            menu::TextStyle st;
            st.font = f.font;
            if (const auto it = m.spacing.find(f.font->name); it != m.spacing.end()) st.spacing = it->second;
            st.scale_x = f.sx * sx, st.scale_y = f.sy * sy;
            // (the pad's buttons, "%B..": the Gaiji font's, at its own size; the photo pause's movie names its keys so)
            if (const auto g = m.font_by_name.find("Gaiji"); g != m.font_by_name.end()) st.gaiji = g->second;
            st.button_colors = m.button_colors;
            st.kanji = m.kanji_face(f.font);
            const auto [bx, by, bw, bh] = race::text_field_box(d);
            const int align = t.align == 2 ? 1 : t.align == 1 ? 2 : 0;
            std::string words = word(d.words);
            menu::TextLayout lay = menu::layout_menu_text_in(words, st, bx, by, bw, bh, align);
            if (fitted_fields_.count(&t) && lay.width > bw && !words.empty()) {
                // Cut to the box's width, "..." after the longest start that fits with it.
                std::string cut = words;
                while (!cut.empty()) {
                    while (!cut.empty()) { // one whole UTF-8 character off the end
                        const unsigned char c = static_cast<unsigned char>(cut.back());
                        cut.pop_back();
                        if ((c & 0xC0) != 0x80) break;
                    }
                    lay = menu::layout_menu_text_in(cut + "...", st, bx, by, bw, bh, align);
                    if (lay.width <= bw) break;
                }
                words = cut + "...";
            }
            SDL_Texture*& atlas = m.atlases[{f.font, f.variant}];
            if (!atlas) atlas = m.make_texture(menu::shown_atlas(*f.font, f.variant));
            if (!atlas) continue;
            // A text field's colour is the font's (texels of 0x80) modulated by it: its RGB as it is
            // (0xFF white; the pause title's 0x79 a mid gray, as the original shows it), its alpha
            // with 0x80 opaque.
            SDL_FColor c = colour(t.color, d);
            float* rgb[3] = {&c.r, &c.g, &c.b};
            for (int j = 0; j < 3; ++j) *rgb[j] = std::clamp(float((t.color >> (8 * j)) & 0xFF) / 255.0f * d.mul[j] + d.add[j], 0.0f, 1.0f);
            SDL_SetTextureColorMod(atlas, u8(c.r * 255), u8(c.g * 255), u8(c.b * 255));
            SDL_SetTextureAlphaMod(atlas, u8(std::clamp(c.a, 0.0f, 1.0f) * 255));
            const shape::Anchor anchor(to_ui(bx + (align == 1 ? bw * 0.5f : align == 2 ? bw : 0.0f), 0).x); // (picture_shape.h)
            for (const menu::PlacedGlyph& g : lay.glyphs) {
                if (!g.sw || !g.sh) continue;
                SDL_FRect src{float(g.sx), float(g.sy), float(g.sw), float(g.sh)};
                const SDL_FRect dst = to_ui({g.x, g.y, g.w, g.h});
                if (!g.font) { // a double-byte cell, in the field's colour
                    SDL_Texture* cell = m.kanji_cell(st, f.variant, g, src);
                    if (!cell) continue;
                    SDL_SetTextureColorMod(cell, u8(c.r * 255), u8(c.g * 255), u8(c.b * 255));
                    SDL_SetTextureAlphaMod(cell, u8(std::clamp(c.a, 0.0f, 1.0f) * 255));
                    shape::render_texture(m.r, cell, &src, &dst);
                    continue;
                }
                if (g.font != f.font) { // a button of the Gaiji font: its own picture in its colour (as draw_menu_text)
                    SDL_Texture*& other = m.atlases[{g.font, 1}];
                    if (!other) other = m.make_texture(menu::shown_atlas(*g.font, 1));
                    if (!other) continue;
                    scale_to_atlas(src, *g.font, 1);
                    SDL_SetTextureColorMod(other, g.color.r, g.color.g, g.color.b);
                    SDL_SetTextureAlphaMod(other, u8(float(g.color.a) * std::clamp(c.a, 0.0f, 1.0f)));
                    shape::render_texture(m.r, other, &src, &dst);
                    continue;
                }
                scale_to_atlas(src, *f.font, f.variant);
                shape::render_texture(m.r, atlas, &src, &dst);
            }
        }
    }
}

bool RaceHud::ready() const { return impl_->layout.valid() && impl_->pack && !impl_->font_by_name.empty(); }
bool RaceHud::split_ready() const { return ready() && impl_->split[0].valid() && impl_->split[1].valid(); }
bool RaceHud::mph() const { return impl_->mph; }
void RaceHud::set_mph(bool on) {
    if (impl_->mph == on) return;
    impl_->mph = on;
    impl_->speed_faces = impl_->speed_faces_by[on ? 1 : 0]; // the speedometer's faces are by the unit
}

std::string RaceHud::word(const std::string& key) const {
    if (impl_->words) {
        if (const std::string* s = impl_->words->find("RaceDisplay", key)) return *s;
        for (const std::string& page : impl_->words->pages())
            if (const std::string* s = impl_->words->find(page, key)) return *s;
    }
    return key;
}

// A license test's three target times, each with its trophy (mark_1st .. 3rd): RaceLicenseDisplay's
// RaceTimeDisplays (members 0x3F30 + 0x70 k, set up by vf9 0x3BD150, placed by vf34 0x3BD808): the time
// ending at x 608, tied to the screen's right side (anchors 13, 0), baselines 110, 138, 166; the trophy
// at its own size, its right bottom corner 15 units left of the time and 8 below the baseline (+0x44 / +0x45:
// -15, 8). A grade with no time (the coffee breaks' bronze) keeps its line and trophy, its time dashes. They are on faders of
// their own (`targets_opacity`), not the display's, and stay over the results page (the original's pass page shows them over
// the live scene).
void RaceHud::Impl::draw_targets(const HudState& s) {
    const float o = std::clamp(s.targets_opacity, 0.0f, 1.0f);
    if (o <= 0) return;
    if (s.targets[0] <= 0 && s.targets[1] <= 0 && s.targets[2] <= 0) return; // (no times read: no lines)
    const FontSpec times = font("hn_20R");
    static const char* const kMarks[3] = {"mark_1st", "mark_2nd", "mark_3rd"};
    for (int k = 0; k < 3; ++k) {
        const DisplayPlace at{0, 608, 110 + 28 * k, 0, 0, 13, 0};
        const float left = draw_text(times, race::place_x(at, true), float(at.y), kEndsAtPen | kPlain, kTextGray, o, race::format_lap_time(s.targets[k] > 0 ? s.targets[k] : -1));
        const Picture& mark = picture(kMarks[k]);
        draw_picture(mark, {left - 15 - mark.w, float(at.y) + 8 - mark.h, mark.w, mark.h}, kNeutral, o);
    }
}

void RaceHud::draw_license_targets(Ui&, const HudState& s) {
    if (!ready()) return;
    impl_->cur = &impl_->layout;
    impl_->draw_targets(s);
}

// Position, lap count and the three times.
void RaceHud::Impl::draw_top(const HudState& s) {
    const float o = s.opacity;
    if (const DisplayPlace* p = cur->find(element::kPositionWord); p && s.show_position && !s.license) draw_at("JP/position", *p, kNeutral, o);
    if (const DisplayPlace* p = cur->find(element::kPosition); p && s.show_position && !s.license) {
        const DisplayRect at = draw_at("position_base", *p, kNeutral, o);
        // (the original's one digit; our bigger fields' places past 9 in two, squeezed into the base's width)
        const int place = std::clamp(s.place, 0, 99);
        const std::string digits = std::to_string(place);
        const FontSpec f = font("FC_26");
        const float width = text_width(f, digits), room = at.w - 8;
        const float squeeze = place > 9 && room > 0 && width > room ? room / width : 1;
        draw_text(f, at.x + at.w / 2 - 1 + (place == 1 ? 4.0f : 0.0f), at.y + at.h - 19, kCentered | kMiddleOfLine, kTextGray, o, digits, squeeze);
    }
    // A license test that counts cones (RaceLicenseDisplay: set up 0x3BD974 .. 0x3BD9D8, shown by vf2 0x3BCE70 while the test's
    // cone count 0x35DF00 is over 0, on the display's fader): in place of the lap count, the cones knocked down of the test's
    // (a RaceRichCountDisplay at the lap count's place, 135, 74, 100 wide, the same anchors), and in place of the word "Lap"
    // the picture `pylon` drawn 30 x 35 at (135, 20) (✔ the original's coffee break on a console: "3/100" under a cone).
    const bool cone_count = s.license && s.cones_total > 0;
    if (const DisplayPlace* p = cur->find(element::kLapWord); p && cone_count) {
        DisplayPlace q = *p;
        q.y = 20, q.w = 30, q.h = 35;
        draw_at("pylon", q, kNeutral, o);
    }
    if (const DisplayPlace* p = cur->find(element::kLapWord); p && s.show_lap && !s.no_lap && !cone_count) draw_at("JP/lap", *p, kNeutral, o);
    if (const DisplayPlace* p = cur->find(element::kLapCount); p && ((s.show_lap && !s.no_lap) || cone_count)) {
        char buf[32];
        if (cone_count) std::snprintf(buf, sizeof buf, "%d/%d", std::clamp(s.cones, 0, 999), s.cones_total);
        else if (s.laps > 0) std::snprintf(buf, sizeof buf, "%d/%d", std::clamp(s.lap, 0, 999), s.laps);
        else std::snprintf(buf, sizeof buf, "%d", std::clamp(s.lap, 0, 999));
        // By its width from the anchor, squeezed into the element's width; the baseline at y.
        const FontSpec f = font("FC_26", 80);
        float width = text_width(f, buf), squeeze = 1;
        if (p->w > 0 && width > float(p->w)) squeeze = float(p->w) / width, width = float(p->w);
        DisplayPlace q = *p;
        q.w = q.h = 0; // (its own width, not the element's)
        const DisplayRect at = race::place_rect(q, width, 0, true);
        draw_text(f, at.x, float(p->y), 0, kTextGray, o, buf, squeeze);
    }
    const FontSpec times = font("hn_20R");
    if (const DisplayPlace* p = cur->find(element::kLapTime); p && s.show_time) {
        // (a half's ends at its place; on a picture wider than the halves' own 4:3 it keeps its side of the screen)
        DisplayPlace q = *p;
        if (s.split == 1) q.anchor_x |= 12;
        const float left = draw_text(times, race::place_x(q, true), float(p->y), ((q.anchor_x & 3) == 1 ? kEndsAtPen : kCentered) | kPlain, kTextGray, o, race::format_lap_time(s.lap_ms));
        // The stopwatch ends 8 units left of the text and 7 below its baseline.
        const Picture& watch = picture("GT4_meter_texture_laptime");
        draw_picture(watch, {left - 8 - watch.w, float(p->y) + 7 - watch.h, watch.w, watch.h}, kNeutral, o);
    }
    const bool with_total = cur == &total; // (0x3A2480: "Total Time" over the race's time, "Best Lap" over the best lap)
    if (const DisplayPlace* p = cur->find(element::kBestWord); p && s.show_time) draw_at(s.bspec || with_total ? "JP/total_time" : "JP/best_time", *p, kNeutral, o);
    if (const DisplayPlace* p = cur->find(element::kTotalTime); p && s.show_time)
        draw_text(times, race::place_x(*p, true), float(p->y), kCentered | kPlain, kTextGray, o, race::format_total_time(s.total_ms));
    if (const DisplayPlace* p = cur->find(element::kBestTime); p && s.show_time)
        draw_text(times, race::place_x(*p, true), float(p->y), kCentered | kPlain, kTextGray, o, race::format_lap_time(s.best_ms));
    if (s.license && s.show_time) {
        draw_targets(s);
    } else {
        if (const DisplayPlace* p = cur->find(element::kLastWord); p && s.show_time) draw_at(with_total ? "JP/best_time" : "JP/last_time", *p, kNeutral, o);
        if (const DisplayPlace* p = cur->find(element::kLastTime); p && s.show_time)
            draw_text(times, race::place_x(*p, true), float(p->y), kCentered | kPlain, kTextGray, o, race::format_lap_time(s.last_ms));
    }
    {
        const EdgeScope middle(0); // (the lines in the middle stay there)
        draw_words(s);
    }
    draw_refuel(s);
    // The status line (member 0x228C): over the driver's panel at (320, 348), over the chase views'
    // at (320, 430); `hn_20R`.
    std::optional<EdgeScope> bottom; // (the upper half's line stays by the middle)
    if (!(s.split == 1 && s.half == 0)) bottom.emplace(1);
    std::optional<TextFrameScope> shifted; // (a stacked half's: drawn with the panel, 0x39FFF8)
    if (s.split == 1 && text_frame) {
        race::DisplayFrame f = *text_frame;
        f.shift_y = 240;
        shifted.emplace(f);
    }
    const float sx = s.split == 2 ? 203.0f - race::anchor_push(game_area::side()) : 320.0f;
    const float sy = s.split == 1 ? 430.0f - 240 : s.split == 2 ? 380.0f : s.driver_view ? 348.0f : 430.0f;
    draw_status(s, sx, sy);
}

void RaceHud::Impl::draw_refuel(const HudState& s) {
    const float o = s.opacity;
    // The refuel bar (RaceRefuelMeter::vf6 0x3A59D8): a 256 x 26 plate at (320, 58), both ways centered, the bar from x + 15 by the
    // share of 155 in the meters' blue, the scale 157 x 12 over it at (x + 14, y + 7), "fuel/tank" ending at x + 241.
    if (s.refuel && s.refuel_tank > 0) {
        const DisplayRect at{320 - 128, 58 - 13, 256, 26};
        draw_picture(picture("refuel_bg"), at, kNeutral, o);
        const float share = std::clamp(s.refuel_fuel / s.refuel_tank, 0.0f, 1.0f);
        if (share > 0) draw_picture(picture("refuel_bar"), {at.x + 15, at.y, 155 * share, 26}, kRefuelTint, o, 1, true);
        draw_picture(picture("refuel_scale"), {at.x + 14, at.y + 7, 157, 12}, kNeutral, o);
        char b[32];
        std::snprintf(b, sizeof b, "%d/%d", int(s.refuel_fuel + 0.5f), int(s.refuel_tank + 0.5f));
        draw_text(font("hn_20R"), at.x + 14 + 227, at.y + 18, kEndsAtPen, kRefuelTint, o, b);
    }
}

// The status line's words or the wrong-way sign, about (sx, sy).
void RaceHud::Impl::draw_status(const HudState& s, float sx, float sy) {
    const float o = s.opacity;
    const int h = s.half & 1;
    const float dt = since(s.time, wrong_way_time[h]);
    race::Blinker& wb = wrong_way_blinkers[h];
    const bool show_wrong = s.wrong_way && (s.status.empty() || s.status_opacity <= 0) && !s.bspec && !s.replay;
    if (show_wrong && wb.count == 0) wb.phase = 0;
    wb.set(show_wrong ? -1 : 0, false);
    wb.step(dt);
    if (!s.status.empty() && s.status_opacity > 0) {
        if (mod_use_eurostile && eurostile_font.ready()) {
            const SDL_FColor fc = s.status_red ? SDL_FColor{1.0f, 0.36f, 0.40f, o * s.status_opacity} : SDL_FColor{0.98f, 0.99f, 1.0f, o * s.status_opacity};
            active_ui_font().draw(r, 13.5f, sx, sy, 2, fc, s.status, 1.0f, 1.0f, [](float cx, float cy) { return to_ui(cx, cy); });
        } else {
            draw_text(font("hn_20R"), sx, sy, kCentered, s.status_red ? 0x800000C8u : kTextGray, o * s.status_opacity, s.status);
        }
    } else if (wb.level > 0) {
        // Wrong-way no-entry sign (RaceDisplay::vf28 0x39D868, status message 0x228C): centered on (sx, sy).
        const Picture& pic = picture("GT4_meter_texture_wrongway");
        draw_picture(pic, {sx - pic.w * 0.5f, sy - pic.h * 0.5f, pic.w, pic.h}, 0x80FFFFFFu, o * wb.level);
    }
}

// The lap's line, the middle message and the A-spec points: on their own times, not under the display's fade (the single
// display's fader +0xBC that takes the rest out after the player's finish, 0x3A1568; ✔ the original's chase race: the panels
// gone 1.25 s after the line, FINISH, the lap's line and the points on). A two-player half's lap line and points fade with it.
void RaceHud::Impl::draw_words(const HudState& s) {
    const float o = s.split ? s.opacity : 1.0f;
    if (mod_use_eurostile && eurostile_font.ready()) {
        const auto ui_pt = [](float cx, float cy) { return to_ui(cx, cy); };
        const bool has_event = !s.event.empty() && s.event_opacity > 0;
        const bool has_gap = !s.event_gap.empty() && s.event_gap_opacity > 0;
        if (has_event || has_gap) {
            const float a = o * (has_event ? s.event_opacity : s.event_gap_opacity);
            const float w = 136.0f, row_h = 17.0f, h = has_gap ? row_h * 2.0f : row_h;
            const float x0 = 320.0f - w * 0.5f, y0 = 131.0f;
            // Unified translucent navy background (#0A101C98, ~60%) matching BEST/LAST and the GT7 standings tower.
            const SDL_FColor bg{10.0f / 255.0f, 16.0f / 255.0f, 28.0f / 255.0f, 152.0f / 255.0f * a};
            const SDL_FColor border{1.0f, 1.0f, 1.0f, 0.22f * a};
            mod_box({x0, y0, w, h}, bg);
            // Hairline border
            mod_box({x0, y0, w, 0.6f}, border);
            mod_box({x0, y0 + h - 0.6f, w, 0.6f}, border);
            mod_box({x0 + w - 0.6f, y0, 0.6f, h}, border);
            if (has_gap) {
                const SDL_FColor accent = s.event_gap_lead ? SDL_FColor{48.0f / 255.0f, 152.0f / 255.0f, 1.0f, a}
                                                           : SDL_FColor{220.0f / 255.0f, 32.0f / 255.0f, 48.0f / 255.0f, a};
                mod_box({x0, y0, 2.2f, h}, accent);
                mod_box({x0 + 4.0f, y0 + row_h - 0.3f, w - 8.0f, 0.6f}, {1.0f, 1.0f, 1.0f, 0.16f * a});
            } else {
                mod_box({x0, y0, 0.6f, h}, border);
            }
            const SDL_FColor label_c{196.0f / 255.0f, 204.0f / 255.0f, 216.0f / 255.0f, a};
            const SDL_FColor white_c{1.0f, 1.0f, 1.0f, a};
            const EurostileFont& uif = active_ui_font();
            if (has_event) {
                const size_t sp = s.event.find(' ');
                if (sp != std::string::npos) {
                    const size_t val_pos = s.event.find_first_not_of(' ', sp);
                    const std::string_view label(s.event.data(), sp);
                    const std::string_view val = val_pos != std::string::npos ? std::string_view(s.event.data() + val_pos) : std::string_view{};
                    uif.draw(r, 9.5f, x0 + 8.0f, y0 + 12.0f, 0, label_c, label, 1.0f, 0.0f, ui_pt);
                    const float vw = eurostile_font.measure(10.5f, val);
                    const float xs = vw > w - 42.0f ? (w - 42.0f) / vw : 1.0f;
                    eurostile_font.draw(r, 10.5f, x0 + w - 7.0f, y0 + 12.0f, 1, white_c, val, xs, 0.0f, ui_pt);
                } else {
                    const float ew = uif.measure(10.5f, s.event);
                    const float xs = ew > w - 14.0f ? (w - 14.0f) / ew : 1.0f;
                    uif.draw(r, 10.5f, 320.0f, y0 + 12.0f, 2, white_c, s.event, xs, 0.0f, ui_pt);
                }
            }
            if (has_gap) {
                const float ga = o * s.event_gap_opacity;
                const float ry = y0 + row_h + 12.0f;
                const SDL_FColor glc{196.0f / 255.0f, 204.0f / 255.0f, 216.0f / 255.0f, ga};
                const SDL_FColor gc = s.event_gap_lead ? SDL_FColor{96.0f / 255.0f, 188.0f / 255.0f, 1.0f, ga}
                                                       : SDL_FColor{1.0f, 92.0f / 255.0f, 102.0f / 255.0f, ga};
                uif.draw(r, 9.2f, x0 + 8.0f, ry, 0, glc, "GAP", 1.0f, 0.0f, ui_pt);
                const float gw = eurostile_font.measure(10.5f, s.event_gap);
                const float xs = gw > w - 46.0f ? (w - 46.0f) / gw : 1.0f;
                eurostile_font.draw(r, 10.5f, x0 + w - 7.0f, ry, 1, gc, s.event_gap, xs, 0.0f, ui_pt);
            }
        }
        // Overtake / overtaken indicator (dynamically placed below the event/gap card so they never overlap).
        if (!s.license && s.field_size >= 2 && s.standings.size() >= 2) {
            if (s.time < ot_last_time - 0.5 || ot_last_field != s.field_size) {
                ot_last_place = 0;
                ot_banner_end = -1.0;
                ot_delta = 0;
                ot_rival.clear();
            }
            ot_last_field = s.field_size;
            ot_last_time = s.time;
            if (s.time >= 2.0 && ot_last_place > 0 && s.place != ot_last_place) {
                const int gained = ot_last_place - s.place;
                size_t me_idx = s.standings.size();
                for (size_t i = 0; i < s.standings.size(); ++i)
                    if (s.standings[i].player) {
                        me_idx = i;
                        break;
                    }
                std::string rival;
                if (me_idx < s.standings.size()) {
                    if (gained > 0 && me_idx + 1 < s.standings.size()) rival = s.standings[me_idx + 1].name;
                    else if (gained < 0 && me_idx > 0) rival = s.standings[me_idx - 1].name;
                }
                ot_delta = gained;
                ot_new_place = s.place;
                ot_rival = std::move(rival);
                ot_banner_end = s.time + 2.2;
            }
            ot_last_place = s.place;
            if (ot_banner_end > s.time && ot_delta != 0) {
                const float left = float(ot_banner_end - s.time);
                const float elapsed = 2.2f - left;
                const float fade = std::min(std::clamp(elapsed / 0.15f, 0.0f, 1.0f), std::clamp(left / 0.40f, 0.0f, 1.0f));
                const float a = o * fade;
                if (a > 0.01f) {
                    const bool up = ot_delta > 0;
                    const float bw = 196.0f, bh = 32.0f;
                    const float bx = 320.0f - bw * 0.5f;
                    const float by = has_gap ? 169.0f : has_event ? 152.0f : 131.0f;
                    const SDL_FColor bg{10.0f / 255.0f, 16.0f / 255.0f, 28.0f / 255.0f, 152.0f / 255.0f * a};
                    const SDL_FColor border{1.0f, 1.0f, 1.0f, 0.22f * a};
                    const SDL_FColor accent = up ? SDL_FColor{46.0f / 255.0f, 224.0f / 255.0f, 138.0f / 255.0f, a}
                                                 : SDL_FColor{220.0f / 255.0f, 32.0f / 255.0f, 48.0f / 255.0f, a};
                    const SDL_FColor badge = up ? SDL_FColor{24.0f / 255.0f, 152.0f / 255.0f, 92.0f / 255.0f, 235.0f / 255.0f * a}
                                                : SDL_FColor{200.0f / 255.0f, 20.0f / 255.0f, 32.0f / 255.0f, 240.0f / 255.0f * a};
                    mod_box({bx, by, bw, bh}, bg);
                    mod_box({bx, by, bw, 0.6f}, border);
                    mod_box({bx, by + bh - 0.6f, bw, 0.6f}, border);
                    mod_box({bx + bw - 0.6f, by, 0.6f, bh}, border);
                    mod_box({bx, by, 2.4f, bh}, accent);
                    // Crisp geometric chevron arrow (up for overtake, down for overtaken).
                    const float ax = bx + 12.5f, ay = by + bh * 0.5f, dy = up ? -2.6f : 2.6f;
                    const float t = 1.4f;
                    mod_quad({{ax - 4.4f, ay - dy - t * 0.5f}, {ax, ay + dy - t * 0.5f}, {ax, ay + dy + t * 0.5f}, {ax - 4.4f, ay - dy + t * 0.5f}},
                             {accent, accent, accent, accent});
                    mod_quad({{ax, ay + dy - t * 0.5f}, {ax + 4.4f, ay - dy - t * 0.5f}, {ax + 4.4f, ay - dy + t * 0.5f}, {ax, ay + dy + t * 0.5f}},
                             {accent, accent, accent, accent});
                    // Right delta badge (+1 / -1) and new position (P4 / P5).
                    const std::string delta_str = (up ? "+" : "") + std::to_string(ot_delta);
                    const std::string pos_str = "P" + std::to_string(ot_new_place);
                    const float pill_w = 31.0f, pill_h = 16.0f;
                    const float px = bx + bw - pill_w - 6.0f, py = by + (bh - pill_h) * 0.5f;
                    mod_box({px, py, pill_w, pill_h}, badge);
                    eurostile_font.draw(r, 10.5f, px + pill_w * 0.5f, py + 11.8f, 2, {1.0f, 1.0f, 1.0f, a}, delta_str, 1.0f, 0.0f, ui_pt);
                    const float pos_w = eurostile_font.measure(10.0f, pos_str);
                    const float pos_right = px - 5.5f;
                    eurostile_font.draw(r, 10.0f, pos_right, by + 19.8f, 1, {1.0f, 1.0f, 1.0f, a}, pos_str, 1.0f, 0.0f, ui_pt);
                    // Title + elided rival name in UI font, strictly bounded so it never touches P# or +1/-1.
                    const EurostileFont& uif = active_ui_font();
                    const float text_x = bx + 22.5f;
                    const float max_name_w = std::max(0.0f, (pos_right - pos_w - 6.0f) - text_x);
                    uif.draw(r, 10.8f, text_x, by + 13.0f, 0, accent, up ? "OVERTAKE" : "OVERTAKEN", 1.0f, 0.0f, ui_pt);
                    if (!ot_rival.empty() && max_name_w > 12.0f) {
                        std::string shown = ot_rival;
                        if (uif.measure(8.4f, shown) > max_name_w) {
                            while (!shown.empty() && uif.measure(8.4f, shown + "...") > max_name_w) shown.pop_back();
                            if (!shown.empty()) shown += "...";
                        }
                        if (!shown.empty())
                            uif.draw(r, 8.4f, text_x, by + 25.0f, 0, {235.0f / 255.0f, 240.0f / 255.0f, 246.0f / 255.0f, a}, shown, 1.0f, 0.0f, ui_pt);
                    }
                }
            }
        }
        if (!s.message.empty() && s.message_opacity > 0) {
            if (const DisplayPlace* p = cur->find(element::kMessage))
                eurostile_font.draw(r, s.split ? 32.0f : 42.0f, race::place_x(*p, true), float(p->y), 2,
                                    {250.0f / 255.0f, 252.0f / 255.0f, 1.0f, s.message_opacity}, s.message, 1.0f, 1.6f, ui_pt);
        }
        if (s.points_opacity > 0) {
            const DisplayPlace* title = cur->find(element::kPointsTitle);
            const DisplayPlace* line = cur->find(element::kPointsLine);
            eurostile_font.draw(r, 18.0f, title ? race::place_x(*title, true) : 320.0f, title ? float(title->y) : 264.0f, 2,
                                {250.0f / 255.0f, 252.0f / 255.0f, 1.0f, o * s.points_opacity}, s.points_title, 1.0f, 1.2f, ui_pt);
            eurostile_font.draw(r, 24.0f, line ? race::place_x(*line, true) : 320.0f, line ? float(line->y) : 304.0f, 2,
                                {96.0f / 255.0f, 188.0f / 255.0f, 1.0f, o * s.points_opacity}, s.points_line, 1.0f, 1.2f, ui_pt);
        }
        return;
    }
    const FontSpec times = font("hn_20R");
    if (const DisplayPlace* p = cur->find(element::kEventLine)) {
        draw_text(times, race::place_x(*p, true), float(p->y), kCentered, kTextGray, o * s.event_opacity, s.event);
        // A gap to another car or to a reference time (0x3A0E40, 0x3A1098: offset (32, 25) with the other car's picture,
        // (0, 25) without; ❓ its red judged from the original's chase race).
        if (!s.event_gap.empty() && s.event_gap_opacity > 0)
            draw_text(times, race::place_x(*p, true) + race::event_gap_offset_x(s.event_gap_car >= 0), float(p->y) + 25, kCentered, s.event_gap_lead ? kMeterBlue : s.split ? 0x800000C8u : 0x800000E6u, o * s.event_gap_opacity, s.event_gap);
    }
    if (const DisplayPlace* p = cur->find(element::kMessage))
        draw_text(font("FC_48", s.split ? 75 : 100), race::place_x(*p, true), float(p->y), kCentered, kTextGray, s.message_opacity, s.message);
    // The A-spec points (members 0x267C and 0x27CC): at their rows where the tables have them (Japan's), else 320, 264 and 304.
    if (s.points_opacity > 0) {
        const DisplayPlace* title = cur->find(element::kPointsTitle);
        const DisplayPlace* line = cur->find(element::kPointsLine);
        draw_text(font("hb_24", 100, 1), title ? race::place_x(*title, true) : 320, title ? float(title->y) : 264,
                  kCentered, kTextGray, o * s.points_opacity, s.points_title, 1, kMessageShadow);
        draw_text(font("hb_24", 130, 1), line ? race::place_x(*line, true) : 320, line ? float(line->y) : 304,
                  kCentered, 0x800086E6u, o * s.points_opacity, s.points_line, 1, kMessageShadow);
    }
}

// The course map with the cars on it; it neither turns nor scrolls.
void RaceHud::Impl::draw_map(const HudState& s, const DisplayRect* box) {
    const DisplayPlace* p = cur->find(element::kMap);
    if ((!p && !box) || !map_texture || !s.show_map || map.image.width <= 0 || map.image.height <= 0) return;
    const float mw = float(map.image.width), mh = float(map.image.height);
    const float k = box ? std::min(box->w / mw, box->h / mh) : s.split ? 0.75f : 1.0f; // (0x39B714: the two-player halves')
    const DisplayRect at = box ? DisplayRect{box->x + (box->w - mw * k) / 2, box->y + (box->h - mh * k) / 2, mw * k, mh * k} : race::place_rect(*p, mw * k, mh * k, true);
    auto marker = [&](const Picture& pic, const HudState::Dot& d, u32 tint, float opacity) {
        float mx, my;
        map.map(d.x, d.z, mx, my);
        draw_picture(pic, {at.x + mx * k - pic.w * k / 2, at.y + my * k - pic.h * k / 2, pic.w * k, pic.h * k}, tint, opacity);
    };
    const Picture& target = picture("point_target");
    const Picture& rival = picture("point_rival");
    const bool lettered = s.letters.size() == s.cars.size() && !s.letters.empty(); // (the network races': carptr_0 .. carptr_5)
    auto letter = [&](size_t i) -> const Picture& { return picture("carptr_" + std::to_string(std::clamp(s.letters[i], 0, 5))); };
    if (!s.cars.empty() && !lettered) marker(target, s.cars[0], 0x80000000u, s.opacity); // the player's, black, under the map
    SDL_SetTextureColorMod(map_texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(map_texture, u8(255 * std::clamp(s.opacity, 0.0f, 1.0f)));
    const SDL_FRect dst = to_ui(at);
    SDL_RenderTexture(r, map_texture, nullptr, &dst); // (the map at its place: the cars are placed on it)
    for (size_t i = 1; i < s.cars.size(); ++i) marker(lettered ? letter(i) : rival, s.cars[i], kNeutral, s.opacity);
    if (lettered) {
        marker(letter(0), s.cars[0], 0x805EA8F2u, s.opacity);
    } else if (!s.cars.empty()) {
        // The player's marker pulses twice a second: up in a tenth of a second, down in three.
        const float t = float(std::fmod(s.time, 0.5));
        const float b = t < 0.25f ? std::min(1.0f, t / 0.1f) : std::max(0.0f, 1.0f - (t - 0.25f) / 0.3f);
        marker(target, s.cars[0], kNeutral, s.opacity * (0.3f + 0.7f * b));
    }
}

void RaceHud::draw_map_on_screen(float x, float y, float k, std::span<const Mark> marks, float opacity) {
    Impl& m = *impl_;
    if (!m.map_texture || opacity <= 0) return;
    const float w = float(m.map.image.width), h = float(m.map.image.height);
    SDL_SetTextureColorMod(m.map_texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(m.map_texture, u8(255 * std::clamp(opacity, 0.0f, 1.0f)));
    const SDL_FRect dst{x, y, w * k, h * k};
    SDL_RenderTexture(m.r, m.map_texture, nullptr, &dst); // (at its place: the cars are placed on it)
    for (const Mark& mk : marks) {
        const Impl::Picture& pic = m.picture(mk.rival ? "point_rival" : "point_target");
        if (!pic.texture) continue;
        float mx, my;
        m.map.map(mk.x, mk.z, mx, my);
        SDL_SetTextureColorMod(pic.texture, 255, 255, 255);
        SDL_SetTextureAlphaMod(pic.texture, u8(255 * std::clamp(opacity, 0.0f, 1.0f)));
        const SDL_FRect d{x + (mx - pic.w / 2) * k, y + (my - pic.h / 2) * k, pic.w * k, pic.h * k};
        shape::render_texture(m.r, pic.texture, nullptr, &d);
    }
}

void RaceHud::draw_monitor_tires(float x0, float y0, float opacity, const HudState& s) {
    if (!ready() || opacity <= 0) return;
    HudState t = s;
    t.opacity = opacity, t.tires_on = true;
    if (!s.tires_on) t.tire_rgb[0] = t.tire_rgb[1] = t.tire_rgb[2] = t.tire_rgb[3] = 0;
    impl_->draw_tires(t, {0, int(x0) + 12, int(y0) + 10, 40, 68, 0, 0});
    t.fuel_on = true;
    if (!s.fuel_on) t.opacity *= 0.25f, t.fuel = 0;
    impl_->draw_fuel(t, {0, int(x0) + 60, int(y0) + 44, 86, 11, 0, 0});
}

void RaceHud::draw_map_box(float cx, float cy, float size, std::span<const Letter> cars, size_t lit) {
    Impl& m = *impl_;
    if (!m.map_texture) return;
    const float w = float(m.map.image.width), h = float(m.map.image.height);
    if (!(w > 0) || !(h > 0)) return;
    const float k = size / std::max(w, h);
    const DisplayRect at{cx - w * k / 2, cy - h * k / 2, w * k, h * k};
    SDL_SetTextureColorMod(m.map_texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(m.map_texture, 255);
    const SDL_FRect dst = to_ui(at);
    SDL_RenderTexture(m.r, m.map_texture, nullptr, &dst); // (at its place: the cars are placed on it)
    // The letters in the race's italic face (❓ the program places the movie's CARPOS_ letters).
    const auto f = m.font("hn_20R", 100, 1);
    for (size_t i = 0; i < cars.size(); ++i) {
        float mx, my;
        m.map.map(cars[i].x, cars[i].z, mx, my);
        m.draw_text(f, at.x + mx * k, at.y + my * k, kCentered | kMiddleOfLine, i == lit ? 0x800080FFu : 0x80FFFFFFu, 1, std::string(1, cars[i].letter));
    }
}

// Ours: the bound clutch's bar (HudState::clutch_shown), a dark track filled left to right in the meters' blue as far as
// the pedal is pressed in.
void RaceHud::Impl::draw_clutch(const DisplayRect& box, const HudState& s) {
    fill(box, 0x30, 0x30, 0x30, s.opacity);
    const float clutch = std::clamp(s.clutch, 0.0f, 1.0f);
    fill({box.x, box.y, box.w * clutch, box.h}, u8(kMeterBlue), u8(kMeterBlue >> 8), u8(kMeterBlue >> 16), s.opacity);
}

// The gear in its pale box (RaceShiftPositionDisplay::vf5 0x3A6DE0, vf11 0x3A6D60): in the meters' font, black, the meters'
// blue x 1.5 x the flash of a new gear (a ramp of 0.15 s); at half while the clutch is open ("R" reverse, "C" a stepless
// gearbox; the font's "K" draws N).
void RaceHud::Impl::draw_gear(const DisplayRect& box, const HudState& s) {
    draw_picture(picture("gear_base"), box, 0x80FFFFFFu, s.opacity);
    const char c = s.gear < 0 ? 'R' : s.gear == 0 ? 'K' : s.stepless ? 'C' : char('0' + std::clamp(s.gear, 1, 9));
    u32 color = 0x80000000u;
    for (int k = 0; k < 3; ++k) color |= u32(std::clamp(float(kMeterBlue >> (8 * k) & 0xFF) * 1.5f * s.gear_flash, 0.0f, 255.0f)) << (8 * k);
    draw_text(font("GT4meter", 100, 1), box.x + box.w / 2, box.y + box.h - 12, kCentered | kMiddleOfLine, color, s.opacity * (s.clutch_closed ? 1.0f : 0.5f), std::string(1, c));
}

// The suggested gear (RaceSuggestedGearDisplay, vf11 0x3A7048 and vf5 0x3A7108) in its box: the digit ("C" for a stepless
// gearbox) in red 0x800000F0, its opacity the fade's level (in over 0.2 s while a gear is suggested, out over 0.2 s, still
// the last gear, when none is), and while the driver brakes for the corner (D +0x41) also the blinker's.
void RaceHud::Impl::draw_suggested_gear(const DisplayRect& box, const HudState& s) {
    const int h = s.half & 1;
    const float dt = since(s.time, gear_time[h]);
    race::Blinker& blink = gear_blinkers[h];
    const bool shown = s.suggested_gear > 0;
    blink.set(s.suggested_blink || !shown ? -1 : 0, true);
    if (shown) gear_shown[h] = s.suggested_gear;
    gear_fade[h] = std::clamp(gear_fade[h] + (shown ? 5.0f : -5.0f) * dt, 0.0f, 1.0f);
    blink.step(dt);
    const float level = gear_fade[h] * (s.suggested_blink ? blink.level : 1.0f);
    if (level <= 0 || gear_shown[h] < 1 || gear_shown[h] > 9) return;
    draw_text(font("GT4meter", 100, 1), box.x + box.w / 2, box.y + box.h / 2, kCentered | kMiddleOfLine, 0x800000F0u, s.opacity * level,
              std::string(1, s.stepless ? 'C' : char('0' + gear_shown[h])));
}

// The chase view's meters at the bottom right: the speed on its plate, the gear, the rev bar.
void RaceHud::Impl::draw_chase_panel(const HudState& s) {
    const PanelForm form = panel_form(s);
    const int R = form.R, B = form.B;
    const u8 right = form.right();
    const float o = s.opacity;
    // (a stacked half's panel: the projection moved 240 up, 0x39F698; its places here already 240 higher)
    std::optional<TextFrameScope> shifted;
    if (s.split == 1 && text_frame) {
        race::DisplayFrame f = *text_frame;
        f.shift_y = 240;
        shifted.emplace(f);
    }
    std::optional<GroupScale> group(std::in_place, lower_shrink[1]);
    if (s.show_gauges) draw_at(mph ? "remote_speed_mph" : "remote_speed_kmph", {0, R - 26, B - 44, 82, 26, right, 0}, kNeutral, o);
    // The digits end where the widest number would.
    const FontSpec meter = font("GT4meter", 100, 1);
    const DisplayPlace speed{0, R - 59, B - 26, 0, 0, right, 1};
    if (s.show_gauges) draw_text(meter, race::place_x(speed, true), float(speed.y), kEndsAtPen, kMeterBlue, o, speed_text(s));
    if (s.clutch_shown) draw_clutch(race::place_rect({0, 320, B - 14, 38, 3, 2, 1}, 38, 3, true), s);
    if (s.show_gear) {
        draw_gear(race::place_rect({0, R - 114, B - 44, 24, 26, right, 0}, 24, 26, true), s);
        draw_suggested_gear(race::place_rect({0, R - 143, B - 45, 44, 32, right, 0}, 44, 32, true), s);
    }
    // The rev bar: the unlit bar in black at half strength, the lit part over it, and a red line
    // over the part past the red line.
    if (s.show_gauges) {
        const DisplayPlace bar{0, R - 26, B, 160, 10, right, 1};
        const Picture& pic = picture("rev_bar");
        const DisplayRect at = race::place_rect(bar, pic.w, pic.h, true);
        draw_picture(pic, at, 0x80000000u, o * 0.5f);
        draw_picture(pic, at, 0x80FFFFFFu, o, race::rev_bar_fraction(s.rpm, s.red_line));
        const float x0 = at.x + 0.70625f * at.w, x1 = at.x + at.w - 1, y0 = at.y - 3, y1 = at.y - 1, a = o * float(0x70) / 128.0f;
        triangles({vertex(x0, y0, 0x99, 0, 0, a), vertex(x1, y0, 0x99, 0, 0, a), vertex(x1, y1, 0x99, 0, 0, a), vertex(x0, y0, 0x99, 0, 0, a),
                   vertex(x1, y1, 0x99, 0, 0, a), vertex(x0, y1, 0x99, 0, 0, a)});
    }
    group.reset();
    draw_small_parts(s, false);
}

// A hybrid's panel (RacePriusPanel: placed 0x3A9F00, drawn 0x3AA0A8) in place of the others, its rectangle 617, 459, 406 x 42 tied to
// its right and bottom edges (0x3A1970) and its parts placed from them (L 211, R 617, B 459): the base picture at the top left; the
// speed, the mileage and the fuel (hc_20 at 108 %) ending at R - 300, R - 145 and R - 36 on the line B - 12; the stability lamp at
// the bottom right (0x800099FF: at half while the control is on, blinking while it acts), the brake's at the bottom left
// (0x800000C8, the handbrake past 0.25); the energy monitor (RacePriusHybridDisplay) with its bottom left at 26, 455.
void RaceHud::Impl::draw_hybrid_panel(const HudState& s) {
    const float o = s.opacity;
    constexpr float R = 617, B = 459, W = 406, H = 42, L = R - W;
    draw_picture(picture(mph ? "meter_prius_base_mph" : "meter_prius_base_kmph"), {L, B - H, W, H}, kNeutral, o);
    const FontSpec f = font("hc_20", 108);
    draw_text(f, R - 300, B - 12, kEndsAtPen, kMeterBlue, o, speed_text(s));
    // (0x3A99F0: x 10 rounded, of 0 .. 99.9; the tens a space when 0)
    const int tenths = int(std::clamp(s.hybrid_mileage, 0.0f, 99.9f) * 10 + 0.5f);
    const char mileage[] = {char(tenths / 100 > 0 ? '0' + tenths / 100 : ' '), char('0' + tenths % 100 / 10), '.', char('0' + tenths % 10), 0};
    draw_text(f, R - 145, B - 12, kEndsAtPen, 0x80B58F43u, o, mileage);
    // (0x3A9B90: thousandths of the liters, of 0 .. 9.999)
    char fuel[16];
    std::snprintf(fuel, sizeof fuel, "%4d", int(std::clamp(s.hybrid_fuel, 0.0f, 9.999f) * 1000));
    draw_text(f, R - 36, B - 12, kEndsAtPen, 0x800363FDu, o, fuel);
    hybrid_lamp.step(since(s.run_time, hybrid_lamp_time));
    hybrid_lamp.set(s.hybrid_lamp == 3 ? -1 : 0, false);
    const Picture& lamp = picture("meter_prius_vsc");
    draw_picture(lamp, {R - lamp.w, B - lamp.h, lamp.w, lamp.h}, 0x800099FFu, o * (s.hybrid_lamp == 3 ? hybrid_lamp.level : s.hybrid_lamp * 0.5f));
    const Picture& brake = picture("meter_prius_brake");
    draw_picture(brake, {L, B - brake.h, brake.w, brake.h}, 0x800000C8u, o * (s.hybrid_brake ? 1.0f : 0.0f));
    if (!monitor_read && pack) {
        monitor_read = true;
        try {
            gt3r::Tex1::Image image;
            if (const menu::ImagePack::Entry* e = pack->find("image/prius_monitor.png"); e && monitor.load(pack->read(*e), image))
                monitor_picture = {make_texture(image), float(image.width), float(image.height)};
        } catch (const std::exception& e) {
            LOG_WARN("Race display: picture prius_monitor: %s", e.what());
        }
    }
    const float dt = since(s.run_time, monitor_time);
    if (!monitor_picture.texture) return;
    SDL_UpdateTexture(monitor_picture.texture, nullptr, monitor.pixels(s.hybrid_flags, s.hybrid_store, dt).data(), monitor.width() * 4);
    draw_picture(monitor_picture, {26, 455 - monitor_picture.h, monitor_picture.w, monitor_picture.h}, kNeutral, o);
}

// The panels' smaller parts at the places the panels give them (docs/formats/race_display.md
// "Driver's views", "Chase views"): the warning signs, the shift lamp, the sideways G meter, and in
// the driver's views the odometer, in the chase views the pedals, the tire wear and the fuel.
// ❓ How each part's value moves its picture is judged (their drawing routines are not read) but for the G meter's
// and the shift lamp's (below): a sign unlit at a third (the aids' work is not given by the simulation), the bars
// filled by their share.
// The tire diagram (RaceTireWearDisplay 0x3A5FD8): the car's picture and over it each wheel as a 6 x 11 box at its
// place in the 40 x 68 picture (table 0x6A1520: (4, 8), (30, 8), (4, 50), (30, 50)), in the color of its wear level.
void RaceHud::Impl::draw_tires(const HudState& s, const DisplayPlace& place) {
    if (!s.tires_on) return;
    const float o = s.opacity;
    const Picture& car = picture("tire_wear");
    const DisplayRect at = race::place_rect(place, car.w, car.h, true);
    if (at.w <= 0 || at.h <= 0) return;
    draw_picture(car, at, 0x80877B80u, o, 1, true); // (RaceTireWearDisplay's +0x1C)
    static const int kAt[4][2] = {{4, 8}, {30, 8}, {4, 50}, {30, 50}};
    const float sx = at.w / 40, sy = at.h / 68;
    for (int w = 0; w < 4; ++w) {
        const u32 c = s.tire_rgb[w];
        fill({at.x + kAt[w][0] * sx, at.y + kAt[w][1] * sy, 6 * sx, 11 * sy}, u8(c), u8(c >> 8), u8(c >> 16), o);
    }
}

// The steering display (RaceSteeringDisplay, vf5 0x1CB990 in SCUS-97436): the picture of a steering wheel, 170 x 170 about
// (320, 450), its lower part below the screen, turned a quarter for full lock, at 0x3EE00000 (0.4375) of the display.
// (The original draws it four times between the last frame's angle and this one's, a blur; once here.)
void RaceHud::Impl::draw_steering(const HudState& s) {
    const Picture& p = picture("replay_sign_gtforce");
    if (!p.texture || !s.steering || s.opacity <= 0) return;
    const Rgba8 c = race::gs_color(kNeutral, s.opacity * 0.4375f);
    SDL_SetTextureColorMod(p.texture, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(p.texture, c.a);
    const SDL_FRect at = to_ui({320 - p.w / 2, 450 - p.h / 2, p.w, p.h});
    SDL_RenderTextureRotated(r, p.texture, nullptr, &at, double(std::clamp(*s.steering, -1.0f, 1.0f)) * 90, nullptr, SDL_FLIP_NONE);
}

void RaceHud::Impl::draw_small_parts(const HudState& s, bool driver) {
    const float o = s.opacity;
    const PanelForm form = driver ? PanelForm{0, 640, 320, 452, false} : panel_form(s);
    const int C = form.C, B = form.B, L = form.L;
    const u8 left = form.side ? 0 : 4, left_middle = form.side ? 2 : 6;
    // (side by side the left group stands 26 further left: L + 0, 32, 80 and 92 ..)
    const int at_pedals = form.side ? 0 : 26, at_tires = form.side ? 32 : 58, at_fuel = form.side ? 80 : 107, at_signs = form.side ? 92 : 119;
    // The signs (RaceIndicator::vf5 0x3A6C28): a picture under a color scaled by its level (a state's half; 3 blinking: 0.1 s on,
    // then out over 0.07 s, every 0.2 s), the greater of this frame's and the last's; black when out.
    {
        static const char* kNames[3] = {"sign_asm", "sign_brake", "sign_oil"};
        static constexpr u32 kTints[3] = {0x80E3B896u, 0x800000C8u, 0x800000C8u};
        const DisplayPlace places[3] = {driver ? DisplayPlace{0, C - 199, B, 24, 24, 1, 2} : DisplayPlace{0, L + at_signs, B, 24, 24, left_middle, 1},
                                        driver ? DisplayPlace{0, C - 166, B, 24, 24, 1, 2} : DisplayPlace{0, L + at_signs + 28, B, 24, 24, left_middle, 1},
                                        driver ? DisplayPlace{0, C + 166, B, 24, 24, 0, 2} : DisplayPlace{0, L + at_signs + 56, B, 24, 24, left_middle, 1}};
        for (size_t k = 0; k < 3; ++k) {
            const float t = float(std::fmod(s.time, 0.2));
            const float now = s.signs[k] == 3 ? (t < 0.1f ? 1.0f : std::max(0.0f, 1 - (t - 0.1f) / 0.07f)) : float(s.signs[k]) * 0.5f;
            const float level = std::max(now, std::exchange(sign_levels[s.half & 1][k], now));
            u32 tint = 0x80000000u;
            for (int c = 0; c < 3; ++c) tint |= u32(float(kTints[k] >> (8 * c) & 0xFF) * level) << (8 * c);
            const Picture& p = picture(kNames[k]);
            const GroupScale group(driver ? Shrink{} : lower_shrink[0]);
            if (s.show_signs) draw_picture(p, race::place_rect(places[k], p.w, p.h, true), tint, o, 1, true);
        }
    }
    if (!driver) draw_shift_lamp(s, false);
    // The sideways G meter: its base, and its point moved along it (none side by side).
    if (!form.side && s.show_g_meter && !s.steering) {
        const DisplayRect base = draw_at("g_meter_base", {0, C, B, 214, 24, 2, u8(driver ? 2 : 1)}, kNeutral, o);
        const Picture& pt = picture("g_meter_point");
        if (pt.texture && base.w > 0) {
            // (RaceSideGravityMeter::vf5 0x3AB240: the value within +-2 (+0x20) as a share of 2, the point's middle that share
            // of 0.9439 (+0x24) of the half width right of the middle, 8 below the top.)
            const float k = std::clamp(s.lateral_g, -2.0f, 2.0f) / 2.0f;
            const float cx = base.x + base.w / 2 + k * (base.w / 2 * 0.9439f), cy = base.y + base.h * (8.0f / 24.0f);
            draw_picture(pt, {cx - pt.w / 2, cy - pt.h / 2, pt.w, pt.h}, kNeutral, o);
        }
    }
    if (driver) return; // (the driver's views' shift lamp and odometer go under the dials: draw_driver_panel)
    const GroupScale group(lower_shrink[0]);
    // The pedals (RaceABMonitor: vf4 0x3A54F8, vf5): the picture, the brake's bar 4 x 56 at (x + 1, y + 4) red and the
    // throttle's at x + w - 5 in the meters' blue, from the bottom (RaceSimpleBarMeter).
    if (s.show_pedals) {
        const Picture& p = picture("pedals");
        const DisplayRect at = race::place_rect({0, L + at_pedals, B, 22, 66, left, 1}, p.w > 0 ? p.w : 22, p.h > 0 ? p.h : 66, true);
        draw_picture(p, at, kNeutral, o);
        auto bar = [&](float x, float v, u32 color) {
            const Rgba8 c = text_color(color, 1);
            const float h = 56 * std::clamp(v, 0.0f, 1.0f), y1 = at.y + 4 + 56;
            if (h <= 0) return;
            triangles({vertex(x, y1 - h, c.r, c.g, c.b, o), vertex(x + 4, y1 - h, c.r, c.g, c.b, o), vertex(x + 4, y1, c.r, c.g, c.b, o),
                       vertex(x, y1 - h, c.r, c.g, c.b, o), vertex(x + 4, y1, c.r, c.g, c.b, o), vertex(x, y1, c.r, c.g, c.b, o)});
        };
        bar(at.x + 1, s.brake, 0x800000F0u);
        bar(at.x + at.w - 5, s.throttle, kMeterBlue);
    }
    if (s.show_tires) draw_tires(s, {0, L + at_tires, B, 40, 68, left, 1});
    // The fuel gauge: the empty bar, the full one over it by what is left.
    if (s.show_fuel) draw_fuel(s, {0, L + at_fuel, B - 30, 86, 11, left, 1});
    if (s.show_fuel && s.nitrous) draw_level({0, L + at_fuel, B - 42, 86, 11, left, 1}, *s.nitrous, 0x800000F0u, s.opacity);
}

// The shift lamp (RaceShiftTimingLampDisplay, vf11 0x3A72F0 and vf5 0x3A7360): blinking while the lamp's state is set,
// else going out; its picture under red 0xFF x 1.5 x the blinker's level, black when out.
void RaceHud::Impl::draw_shift_lamp(const HudState& s, bool driver) {
    const float o = s.opacity;
    const PanelForm form = driver ? PanelForm{0, 640, 320, 452, false} : panel_form(s);
    const int C = form.C, B = form.B;
    const int h = s.half & 1;
    race::Blinker& blink = lamp_blinkers[h];
    blink.step(since(s.time, lamp_time[h]));
    blink.set(s.shift_lamp ? -1 : 0, false);
    if (!s.show_shift_lamp) return;
    const u32 tint = 0x80000000u | u32(std::clamp(255.0f * 1.5f * blink.level, 0.0f, 255.0f));
    if (driver) draw_at("timing_lamp", {0, C + 103, B - 62, 8, 8, 2, 2}, tint, o);
    else {
        const GroupScale group(lower_shrink[1]);
        draw_at("timing_lamp", {0, form.R - 142, B - 28, 8, 8, form.right(), 0}, tint, o);
    }
}

// The driver's views' odometer, six digits: the car's (race::odometer_figure); without one, the miles or kilometers of this race.
void RaceHud::Impl::draw_odometer(const HudState& s, float x, float y) {
    char buf[16];
    const int whole = s.odometer_m ? race::odometer_figure(*s.odometer_m, mph) : int(s.trip_m / (mph ? 1609.344f : 1000.0f));
    std::snprintf(buf, sizeof buf, "%06d", std::clamp(whole, 0, 999999));
    draw_text(font("GT4meter", 60, 1), x, y, kCentered, kMeterBlue, s.opacity, buf);
}

// A round meter: the red zone behind the face (from `red_from` in the value's units; past the
// range: none), the face, the needle with the trail of its move since the last frame.
void RaceHud::Impl::draw_dial(const DisplayRect& at, const std::string& face, const DialShape& shape, float value, float min, float max, float a0,
                              float a1, float red_from, float& last_angle, float opacity) {
    const float cx = at.x + at.w / 2 + shape.ox, cy = at.y + at.h / 2 + shape.oy, radius = shape.radius;
    auto dir = [](float degrees) { return SDL_FPoint{std::cos(degrees * kPi / 180), std::sin(degrees * kPi / 180)}; };
    if (red_from < max) {
        const float from = race::needle_angle(std::max(red_from, min), min, max, a0, a1), to = a1 + 90;
        const float r0 = 0.6833f * radius, r1 = r0 + 0.3109f * radius;
        const int steps = std::max(2, int((to - from) / 10.0f)); // (about 10 degrees a step, whole steps, at least 2)
        std::vector<SDL_Vertex> v;
        for (int k = 0; k < steps; ++k) {
            const SDL_FPoint d0 = dir(from + (to - from) * float(k) / float(steps)), d1 = dir(from + (to - from) * float(k + 1) / float(steps));
            const float a = opacity / 3.0f;
            const SDL_Vertex q[4] = {vertex(cx + d0.x * r0, cy + d0.y * r0, 0x99, 0, 0, a), vertex(cx + d0.x * r1, cy + d0.y * r1, 0x99, 0, 0, a),
                                     vertex(cx + d1.x * r1, cy + d1.y * r1, 0x99, 0, 0, a), vertex(cx + d1.x * r0, cy + d1.y * r0, 0x99, 0, 0, a)};
            v.insert(v.end(), {q[0], q[1], q[2], q[0], q[2], q[3]});
        }
        triangles(v), triangles(v); // (twice, each at a third)
    }
    draw_picture(picture(face), at, 0x80999999u, opacity); // (the face is drawn a fifth brighter than its picture)
    // The needle: a strip from behind the pivot to near the rim, bright along its middle, drawn
    // several times from last frame's angle to this one's.
    const float angle = race::needle_angle(value, min, max, a0, a1);
    if (!needle_set) last_angle = angle;
    const int copies = 5;
    std::vector<SDL_Vertex> v;
    for (int k = 0; k < copies; ++k) {
        const float a = last_angle + (angle - last_angle) * float(k + 1) / float(copies);
        const SDL_FPoint d = dir(a), n{-d.y, d.x};
        const float n0 = shape.tail * radius, n1 = shape.tip * radius, w0 = shape.base_width * radius, w1 = shape.tip_width * radius;
        const float alpha = opacity / 6.0f; // (each copy a sixth, blended over the last: at rest about three fifths)
        const SDL_Vertex base_l = vertex(cx + d.x * n0 + n.x * w0, cy + d.y * n0 + n.y * w0, 0x40, 0, 0, alpha), base_m = vertex(cx + d.x * n0, cy + d.y * n0, 0xC8, 0, 0, alpha),
                         base_r = vertex(cx + d.x * n0 - n.x * w0, cy + d.y * n0 - n.y * w0, 0x40, 0, 0, alpha);
        const SDL_Vertex tip_l = vertex(cx + d.x * n1 + n.x * w1, cy + d.y * n1 + n.y * w1, 0x40, 0, 0, alpha), tip_m = vertex(cx + d.x * n1, cy + d.y * n1, 0xC8, 0, 0, alpha),
                         tip_r = vertex(cx + d.x * n1 - n.x * w1, cy + d.y * n1 - n.y * w1, 0x40, 0, 0, alpha);
        v.insert(v.end(), {base_l, base_m, tip_m, base_l, tip_m, tip_l, base_m, base_r, tip_r, base_m, tip_r, tip_m});
    }
    triangles(v);
    last_angle = angle;
}

// The driver's views' panel at the bottom middle: the speedometer and the rev counter either
// side of the gear, the speed in digits under it.
void RaceHud::Impl::draw_driver_panel(const HudState& s) {
    const int C = 320, B = 452;
    const float o = s.opacity;
    if (s.show_gauges) draw_at("panel_base", {0, C, B, 336, 102, 2, 1}, kNeutral, o);
    // Under the dials, so the speedometer's needle passes over the odometer.
    if (s.show_odometer) draw_odometer(s);
    draw_shift_lamp(s, true);
    const float unit = mph ? 2.2369363f : 3.6f;
    // The speedometer's face: by the car's top speed, in steps of 80 km/h or 50 mph, two to four.
    const int steps = std::clamp(int(s.top_speed * 1.1f / 22.2222f) + 1, 2, 4);
    if (s.show_gauges) {
        if (const race::DialFace* f = race::pick_face(speed_faces, float(steps) * (mph ? 50.0f : 80.0f)))
            draw_dial(race::place_rect({0, C - 168, B - 100, 130, 100, 0, 0}, 130, 100, true), f->picture, {.ox = 1}, std::fabs(s.speed) * unit, f->min, f->max, 56,
                      276, 1e30f, needle_from[0], o);
        if (const race::DialFace* f = race::pick_face(rev_faces, s.rev_dial))
            draw_dial(race::place_rect({0, C + 168, B - 100, 130, 100, 1, 0}, 130, 100, true), f->picture, {.ox = -1}, s.rpm, f->min, f->max, 84, 304, s.red_line,
                      needle_from[1], o);
    }
    // The boost gauge (RaceBoostmeter, the panel's flag +0x1A: a car with a turbocharger), right of the rev counter, 8 further
    // right while the nitrous arc is shown there (the flag +0x1C); 0 .. 2.4 of the intake's pressure over 216 degrees from
    // straight down, the pivot in the middle.
    if (s.show_gauges && s.turbo) {
        const DialShape boost{.ox = 0, .oy = 0, .radius = 27, .tail = -0.5f, .tip = 0.85f, .base_width = 0.044f, .tip_width = 0.02752f};
        draw_dial(race::place_rect(race::boost_gauge_place(s.nitrous.has_value()), 54, 54, true), "boost", boost, s.boost, 0, 2.4f, 0, 216, 1e30f,
                  needle_from[2], o);
    }
    needle_set = true;
    if (s.show_gear) {
        draw_gear(race::place_rect({0, C, B - 64, 24, 26, 2, 1}, 24, 26, true), s);
        draw_suggested_gear(race::place_rect({0, C, B - 111, 44, 34, 2, 2}, 44, 34, true), s);
    }
    const FontSpec meter = font("GT4meter", 100, 1);
    const float width = text_width(meter, "000");
    if (s.show_gauges) draw_text(meter, float(C - 2) + width / 2, float(B - 41), kEndsAtPen, kMeterBlue, o, speed_text(s));
    // The tire diagram (the panel's member 0xB0C) left of the plate, in a race that wears its tires.
    if (s.show_tires) draw_tires(s, {0, C - 294, B + 13, 40, 68, 0, 1});
    if (s.show_gauges) draw_at(mph ? "mph" : "kmph", {0, C, B - 24, 28, 9, 2, 1}, kNeutral, o);
    if (s.clutch_shown) draw_clutch({float(C - 19), float(B - 14), 38, 3}, s);
    draw_small_parts(s, true);
    draw_bars(s, float(C - 168), float(B - 100));
}

// The driver's panel's bars (0x3A8968, from the speedometer's corner x, y): the brake (red, 0x800000F0) at
// x + 121 and the throttle (light blue, 0x80E3B896) at x + 195, `pedal_bar` 20 x 58 filled from y + 79.5 up by the
// pedal. The throttle's picture is mirrored (its quad's u runs from the picture's width to 0, 0x3A8C04); the fuel gauge `fuel_a0` 38 x 64 at x - 22, y + 19 and over it `fuel_a1` lit from the bottom in ten steps
// of the fuel left (its top 60 - 5.2 n, 4 higher from the sixth), red under three steps, else light blue.
void RaceHud::Impl::draw_bars(const HudState& s, float x, float y) {
    const float o = s.opacity;
    auto lit = [&](const Picture& p, float x0, float top, float bottom, float w, u32 tint, bool mirrored = false) {
        if (!p.texture || bottom <= top) return;
        const float h = bottom - top;
        // (The bars' pictures are white where lit and the program's tint brightens past 0x80, which a
        // texture's colour can't: the tint itself is the colour, as the original's light blue shows.)
        const Rgba8 c = race::gs_color(tint, o);
        SDL_SetTextureColorMod(p.texture, u8(tint & 0xFF), u8((tint >> 8) & 0xFF), u8((tint >> 16) & 0xFF));
        SDL_SetTextureAlphaMod(p.texture, c.a);
        float tw = 0, th = 0;
        SDL_GetTextureSize(p.texture, &tw, &th);
        const float crop = p.h > 0 ? h * th / p.h : 0;
        const SDL_FRect src{0, th - crop, tw, crop};
        SDL_FRect dst = to_ui({x0, top, w, h});
        shape::fix(p.texture, dst);
        SDL_RenderTextureRotated(r, p.texture, &src, &dst, 0, nullptr, mirrored ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
    };
    const Picture& bar = picture("pedal_bar");
    const float bottom = y + 23 - 1.5f + 58;
    if (s.show_pedals) {
        lit(bar, x + 121, bottom - std::clamp(s.brake, 0.0f, 1.0f) * 58, bottom, 20, 0x800000F0u);
        lit(bar, x + 195, bottom - std::clamp(s.throttle, 0.0f, 1.0f) * 58, bottom, 20, 0x80E3B896u, true);
    }
    // (its u from the picture's right edge to its left: the arc mirrored to the tachometer's side)
    // The fuel gauge with the panel's flag +0x1B: the followed car's tank more than 0 (RaceDisplay::vf2 0x39E598, 0x354E38),
    // 0 when the race counts no fuel (0x354AF8): as the chase views' gauge (`fuel_on`). (✔ the original's Ice Arena: none.)
    auto draw_arc = [&](float x0, const char* empty, const char* filled, float level, u32 tint, u32 low_tint) {
        const DisplayRect at{x0, y + 19, 38, 64};
        draw_picture(picture(empty), at, kNeutral, o);
        const int n = int(std::clamp(level, 0.0f, 1.0f) * 10 + 0.5f);
        if (n == 0) return;
        const float top = 60 - float(n) * 5.2f - (n >= 6 ? 4 : 0);
        lit(picture(filled), at.x, at.y + top, at.y + 64, 38, n < 3 ? low_tint : tint);
    };
    if (s.fuel_on && s.show_fuel) draw_arc(x - 22, "fuel_a0", "fuel_a1", s.fuel, kMeterBlue, 0x800000C8u);
    // The NOS arc starts 16 pixels in from the tachometer's right edge (x + 336).
    if (s.nitrous && s.show_fuel) draw_arc(x + 336 - 16, "nos_a0", "nos_a1", *s.nitrous, 0x800000F0u, 0x800000F0u);
}

void RaceHud::draw(Ui& ui, const HudState& s) {
    if (!ready()) return;
    // (a display faded out still shows its own words: FINISH and the points after the player's finish)
    const bool faded = s.opacity <= 0;
    if (faded && s.replay) return;
    impl_->cur = s.bspec && !s.replay && impl_->mode1.valid() ? &impl_->mode1 : s.total_display && impl_->total.valid() ? &impl_->total : &impl_->layout;
    // Touch screens: the parts at the bottom corners (the meters, the signs, the fuel) moved clear of the on-screen controls, by
    // where they were last drawn.
    const DisplayRect lower_right = race::take_lower_box(true), lower_left = race::take_lower_box(false);
    const bool touch = !s.split && !s.touch_controls.empty();
    const auto clear = [&](const DisplayRect& box, float dir) {
        const EdgeScope bottom(1);
        return touch && box.w > 0 ? clear_sideways(to_ui(box), s.touch_controls, dir) / scale() : 0.0f;
    };
    const float move_right = clear(lower_right, -1), move_left = clear(lower_left, 1);
    const TouchShiftScope shift(move_right, move_left);
    // Moved that far, a group that would reach the G meter in the middle (213 .. 427 of the canvas, 214 wide about 320, its top 24
    // above the panel's bottom) shrinks about its outer bottom corner, to 70 % at most; if it would still reach it, it goes up
    // clear of the meter's top.
    impl_->lower_shrink[0] = impl_->lower_shrink[1] = Shrink{};
    if (touch && !s.driver_view && !s.bspec) {
        constexpr float kGap = 6, kMiddleL = 320 - 107 - kGap, kMiddleR = 320 + 107 + kGap, kLeast = 0.7f;
        const float meter_top = float(Impl::panel_form(s).B) - 24 - kGap;
        const auto fit = [&](const DisplayRect& box, float outer, float room) {
            Shrink g{std::clamp(room / box.w, kLeast, 1.0f), outer, box.y + box.h, 0};
            if (box.w * g.k > room + 0.5f) g.dy = std::min(0.0f, meter_top - g.py);
            return g;
        };
        if (move_right > 0 && lower_right.w > 0) {
            const float outer = lower_right.x + lower_right.w - move_right; // (its right edge, moved)
            impl_->lower_shrink[1] = fit(lower_right, outer, outer - kMiddleR);
        }
        if (move_left > 0 && lower_left.w > 0) {
            const float outer = lower_left.x + move_left;
            impl_->lower_shrink[0] = fit(lower_left, outer, kMiddleL - outer);
        }
    }
    if (s.split) {
        // A two-player half's display: its canvas 640 x 240 (the first's 10 units lower: RaceSplitDisplayBase::vf9 0x3A29A0), or
        // 426.667 x 480 of the wide one. In a replay with its display off nothing shows (the logo's place is outside both).
        if (!split_ready() || (s.replay && !s.replay_display)) return;
        const OriginScope scope(s.split == 1 ? SDL_FPoint{0, s.half == 0 ? 10.0f : 240.0f} : SDL_FPoint{s.half == 0 ? 0.0f : 320.0f + game_area::side(), 0});
        const TextFrameScope frame(s.split == 1 ? race::stacked_frame(s.half, game_area::side()) : race::side_by_side_frame(game_area::side()));
        // (Side by side wider than 16:9: each half's top parts as at 16:9, at the half's sides and middle, clear of the in-car mirror.)
        struct HalfScope {
            bool on;
            explicit HalfScope(bool side_by_side) : on(side_by_side && game_area::side() > 320.0f / 3 + 0.01f) {
                if (on) race::set_wide_push(96), race::set_half_extra(game_area::side() - 320.0f / 3);
            }
            ~HalfScope() {
                if (on) race::set_wide_push(race::anchor_push(game_area::side())), race::set_half_extra(0);
            }
        };
        std::optional<HalfScope> half_scope(std::in_place, s.split == 2); // (the top parts and the words; the panel has its own form)
        impl_->cur = &impl_->split[s.split - 1];
        if (faded) return impl_->draw_words(s);
        if (s.replay)
            if (const DisplayPlace* p = impl_->cur->find(element::kReplaySign)) {
                const Impl::Picture& sign = impl_->picture("JP/replay");
                DisplayPlace at = *p;
                at.w = at.h = 0;
                impl_->draw_picture(sign, race::place_rect(at, sign.w, sign.h, true), kNeutral, s.opacity);
            }
        // (Stacked on a picture narrower than 4:3: the upper half's top parts and the lower half's panel at the picture's edges.)
        std::optional<EdgeScope> edge;
        if (s.split == 1 && s.half == 0) edge.emplace(-1);
        impl_->draw_map(s);
        impl_->draw_top(s);
        edge.reset();
        half_scope.reset();
        if (s.split == 1 && s.half == 1) edge.emplace(1);
        if (s.show_meter) impl_->draw_chase_panel(s);
        return;
    }
    const auto draw_logo = [&] {
        if (s.logo_opacity <= 0 || !impl_->course_logo.texture) return;
        const EdgeScope bottom(1);
        // The course's logo (member 0x11B0, its right bottom at (604, 441), color 0x80FFFFFF: RaceDisplay::vf9 0x39B9C8) under a
        // replay's opening card, and in a standing start's opening on its own fader, not the display's (❓ its size: the
        // picture's own, judged from the original's replay).
        const Impl::Picture& logo = impl_->course_logo;
        DisplayRect at = race::place_rect(race::kCourseLogo, logo.w, logo.h, true);
        if (touch && !s.replay) at.y -= clear_pedal_labels(to_ui(at), s.touch_controls) / scale();
        impl_->draw_picture(logo, at, kNeutral, (s.replay ? s.opacity : 1.0f) * std::clamp(s.logo_opacity, 0.0f, 1.0f));
    };
    if (faded) {
        draw_logo();
        if (s.license && s.show_time) impl_->draw_targets(s); // (on their own faders)
        return impl_->draw_words(s);
    }
    if (s.replay && s.replay_cover > 0) ui.fill(0, 0, ui.width(), ui.height(), Color{0, 0, 0, u8(std::lround(255 * std::clamp(s.replay_cover, 0.0f, 1.0f)))});
    if (s.replay && s.card_opacity > 0) {
        // A replay's opening card (RaceDisplay::vf45, 0x39C838): the car's name in hb_24 at (320, 220),
        // the line "power  tires  race" in hm_16 at (320, 260), color 0x80C8C8C8.
        const float a = std::clamp(s.card_opacity, 0.0f, 1.0f);
        impl_->draw_text(impl_->font("hb_24", 100, 1), 320, 220, kCentered, kTextGray, s.opacity * a, s.card_title, 1, kMessageShadow);
        impl_->draw_text(impl_->font("hm_16", 100, 1), 320, 260, kCentered, kTextGray, s.opacity * a, s.card_line, 1, kMessageShadow);
    }
    std::optional<EdgeScope> edge; // (the parts below at the top or the bottom of the picture)
    edge.emplace(1);
    draw_logo();
    if (s.replay && !s.replay_display && s.caption_opacity > 0 && !s.caption_title.empty()) {
        // The music's caption at the bottom left: the piece's title, its artist smaller under
        // it (❓ the fonts, places and colour judged from the original's replay). Only with the display off (✔ the original's
        // replay: with the display on, no caption over the meters).
        const float a = s.opacity * std::clamp(s.caption_opacity, 0.0f, 1.0f);
        // (The original's note before the title is not in these fonts: not drawn.)
        const float left = race::place_rect({0, 42, 432, 0, 0, 4, 0}, 1, 1, true).x; // (the left side's on a wide screen)
        impl_->draw_text(impl_->font("hm_16", 90, 1), left, 432, 0, kTextGray, a, s.caption_title);
        if (!s.caption_artist.empty()) impl_->draw_text(impl_->font("hm_16", 70, 1), left, 449, 0, kTextGray, a, s.caption_artist);
    }
    // The playback mode's plate (RaceReplayModeDisplay 0x3AE5E0): black words on it in the middle, 13 down; over the place and
    // the laps (the replay's list draws it after them, 0x39F9C0).
    const auto draw_plate = [&] {
        if (!s.replay || s.mode_opacity <= 0 || s.mode_text.empty()) return;
        const EdgeScope top(-1);
        const DisplayPlace* p = impl_->layout.find(element::kReplayMode);
        const DisplayRect at = race::place_rect(p ? *p : DisplayPlace{element::kReplayMode, 20, 22, 132, 20, 4, 0}, 132, 20, true);
        // (✔ its color on the screen is 0x0086E6 as it is.)
        impl_->draw_picture(impl_->picture("replay_plate"), at, 0x80004373u, s.mode_opacity);
        // (The speed's words are the button font's: "%FGaiji HH".)
        std::string words = s.mode_text;
        const char* face = "hm_16";
        if (words.rfind("%FGaiji ", 0) == 0) words.erase(0, 8), face = "Gaiji";
        impl_->draw_menu_text(face, 1, at.x + at.w / 2, at.y + 13, gt3r::text::HAlign::Center, 0x80000000u, s.mode_opacity, words, at.w * 0.9f, 0.8f, 0.8f);
    };
    // A replay's car name (the text line 0x23DC, hn_20R#1*90,90 in 0x80C8C8C8): at (40, 441) tied to the left and the bottom, moved
    // by the panel's layout 1 (a replay showing the meters) to the middle at 430 (✔ the original's replays: the name at the
    // bottom left without the display, over the gear bar with it).
    const auto draw_car_name = [&](bool panel) {
        if (!s.replay || !s.show_car_name || s.car_name_opacity <= 0 || s.car_name.empty()) return;
        const DisplayPlace at = panel ? DisplayPlace{0, 320, 430, 240, 21, 2, 1} : DisplayPlace{0, 40, 441, 350, 21, 4, 1};
        impl_->draw_text(impl_->font("hn_20R", 90, 1), race::place_x(at, true), float(at.y), panel ? kCentered : 0,
                         kTextGray, s.opacity * std::min(s.car_name_opacity, 1.0f), s.car_name, 1, kMessageShadow);
    };
    if (s.replay_paused) {
        // SimplePause 0x3C3B08: a black strip to the bottom from 438 of 480 down, its line in the middle of 408 .. 448 of 448.
        const SDL_FRect c = canvas(1);
        ui.fill(0, c.y + c.h * 438 / 480, ui.width(), ui.height() - (c.y + c.h * 438 / 480), Color{0, 0, 0, 255});
        impl_->draw_menu_text("hn_14", 1, 320, 461, gt3r::text::HAlign::Center, 0x80A7A5A5u, 1, word("SimplePauseMessage"), 0, 1.07f, 1);
    }
    // A notice of the race's on the event line in a replay with its display off (the photo pause's refusal); with the display on,
    // the event line is the display's own (its lap and section lines too).
    if (s.replay && !s.replay_display && s.event_notice && s.event_opacity > 0 && !s.event.empty())
        if (const DisplayPlace* p = impl_->cur->find(element::kEventLine))
            impl_->draw_text(impl_->font("hn_20R"), race::place_x(*p, true), float(p->y), kCentered, kTextGray, s.event_opacity, s.event);
    if (s.replay && !s.replay_display) {
        // A replay with its display off (the Replay options' Screen Display: Off, the original's
        // default): the small Gran Turismo 4 logo, its right bottom at (604, 441) (member 0x1170), tied to the screen's right
        // side on a wide screen, ❓ at about 60 % (judged from the original's replay; its draw colour is not read).
        const Impl::Picture& logo = impl_->picture("JP/gt_logo_mini");
        if (const float a = s.caption_title.empty() ? s.replay_shown : s.mini_logo; logo.w > 0 && a > 0) impl_->draw_picture(logo, race::place_rect({0, 604, 441, 0, 0, 13, 1}, logo.w, logo.h, true), kNeutral, s.opacity * 0.6f * a);
        draw_car_name(false);
        return draw_plate();
    }
    if (s.replay && s.replay_shown <= 0) return draw_plate();
    edge.reset(), edge.emplace(-1);
    // The map, the place, the laps and the times by the options' parts; a replay's display draws them too (its list 0x39F878
    // by the display's parts +0x58: the options' word when the replay's display is on, RaceDisplay::vf56 0x3A2040), without
    // the REPLAY sign (its message is set up hidden, 0x39B6D4: ✔ the original's replay in Display shows none).
    const bool gt7 = s.gt7 && !s.bspec && !s.license && !s.replay; // (ours; the halves of two players are drawn above)
    const bool mod = ((s.mod && !s.replay) || s.gt7_sucks) && !impl_->mod_id.empty() && !s.bspec && !s.license; // (a mod's HUD; GT7 Sucks also in replays)
    if (mod) {
        impl_->draw_mod(s);
    } else if (gt7) {
        impl_->draw_gt7_top(s);
    } else {
        impl_->draw_map(s);
        impl_->draw_top(s);
    }
    draw_plate();
    edge.reset(), edge.emplace(1);
    draw_car_name(s.show_meter);
    if (s.bspec && !s.replay) {
        impl_->draw_bspec(s, s.tooltip.empty() ? word("Tool Tip1") : s.tooltip);
        return;
    }
    if (!s.tooltip.empty() && !s.replay) impl_->draw_tooltip(s.tooltip, s.opacity);
    if (!s.show_meter) return;
    if (s.steering && !s.split) impl_->draw_steering(s);
    if (mod) return;
    if (s.hybrid) impl_->draw_hybrid_panel(s);
    else if (gt7 && s.driver_view) impl_->draw_gt7_driver(s);
    else if (gt7) impl_->draw_gt7_chase(s);
    else if (s.driver_view) impl_->draw_driver_panel(s);
    else impl_->draw_chase_panel(s);
}

void RaceHud::Impl::draw_menu_text(const char* font_name, int variant, float x, float y, gt3r::text::HAlign align, u32 color, float opacity, const std::string& text,
                                   float max_width, float scale_x, float scale_y) {
    const FontSpec f = font(font_name, 100, variant);
    if (!f.font || text.empty() || opacity <= 0) return;
    menu::TextStyle st;
    st.font = f.font;
    st.scale_x = scale_x, st.scale_y = scale_y;
    if (const auto it = spacing.find(f.font->name); it != spacing.end()) st.spacing = it->second;
    if (const auto g = font_by_name.find("Gaiji"); g != font_by_name.end()) st.gaiji = g->second;
    st.button_colors = button_colors;
    st.kanji = kanji_face(f.font);
    st.align = align, st.valign = gt3r::text::VAlign::Baseline;
    if (max_width > 0) {
        // Squeezed sideways to fit (RaceMessageDisplay::vf5).
        for (int k = 0; k < 2; ++k)
            if (const float w = menu::layout_menu_text(text, st, 0, 0).width; w > max_width) st.scale_x *= max_width / w;
    }
    const Rgba8 c = text_color(color, opacity);
    st.color = {c.r, c.g, c.b, c.a};
    const menu::TextLayout lay = menu::layout_menu_text(text, st, x, y);
    const shape::Anchor anchor(to_ui(x, 0).x); // (a font drawn narrow for a 16:9 TV widens the line about its pen: picture_shape.h)
    for (const menu::PlacedGlyph& g : lay.glyphs) {
        if (!g.sw || !g.sh) continue;
        SDL_FRect src{float(g.sx), float(g.sy), float(g.sw), float(g.sh)};
        SDL_Texture* atlas = nullptr;
        if (!g.font) atlas = kanji_cell(st, f.variant, g, src);
        else {
            SDL_Texture*& a = atlases[{g.font, g.font == f.font ? f.variant : 1}];
            if (!a) a = make_texture(menu::shown_atlas(*g.font, g.font == f.font ? f.variant : 1));
            atlas = a;
            scale_to_atlas(src, *g.font, g.font == f.font ? f.variant : 1);
        }
        if (!atlas) continue;
        SDL_SetTextureColorMod(atlas, g.color.r, g.color.g, g.color.b);
        SDL_SetTextureAlphaMod(atlas, u8(float(g.color.a) * std::clamp(opacity, 0.0f, 1.0f)));
        const SDL_FRect dst = to_ui({g.x, g.y, g.w, g.h});
        shape::render_texture(r, atlas, &src, &dst);
    }
}

void RaceHud::draw_chip(float x, float y, float w, float h, const std::array<u32, 4>& word) {
    int n = 0;
    for (u32 v : word) n += (v >> 24) & 1;
    if (n <= 0) return;
    static const float ends[4][4] = {{1, 1, 1, 1}, {0.5f, 1, 1, 1}, {0.5f, 0.75f, 1, 1}, {0.5f, 0.75f, 0.875f, 1}};
    const bool reversed = (word[0] >> 27) & 1;
    float from = 0;
    for (int i = 0; i < n; ++i) {
        const float to = ends[n - 1][i];
        impl_->fill({x, y + h * (reversed ? 1 - to : from), w, h * (to - from)}, u8(word[size_t(i)]), u8(word[size_t(i)] >> 8), u8(word[size_t(i)] >> 16), 1);
        from = to;
    }
    impl_->draw_picture(impl_->picture((word[0] >> 25) & 1 ? "chip_metalic" : "chip_solid"), {x, y, w, h}, kNeutral, 1);
}

void RaceHud::draw_box(float x, float y, float w, float h, u32 color, float opacity) {
    impl_->fill({x, y, w, h}, u8(color), u8(color >> 8), u8(color >> 16), opacity * std::min(1.0f, float((color >> 24) & 0xFF) / 128.0f));
}

void RaceHud::draw_strip(const std::string& words) { impl_->draw_tooltip(words, 1); }

// RaceFuelMeter::vf6 (0x3A57A8): the empty bar, the full one over it in ten steps of the fuel left (5.2 wide each, from 15, the
// second half 4 further).
void RaceHud::Impl::draw_fuel(const HudState& s, const DisplayPlace& place) {
    if (s.fuel_on) draw_level(place, s.fuel, kMeterBlue, s.opacity);
}

void RaceHud::Impl::draw_level(const DisplayPlace& place, float level, u32 tint, float opacity) {
    draw_at("fuel_b0", place, kNeutral, opacity);
    const int n = int(std::clamp(level, 0.0f, 1.0f) * 10 + 0.5f);
    // (The lit bar is white where lit and the program's tint brightens past 0x80: the tint itself is the color, as the original shows.)
    const Picture& lit = picture("fuel_b1");
    draw_picture(lit, race::place_rect(place, lit.w, lit.h, true), tint, opacity, (float(n) * 5.2f + 15 + (n >= 6 ? 4 : 0)) / 86, true);
}

// RaceTooltipDisplay::vf5 (0x3AE138): a black strip 640 x 42 at the bottom, the line centered 22 down it, squeezed into 15/16 of
// its width.
void RaceHud::Impl::draw_tooltip(const std::string& words, float opacity) {
    fill({-game_area::side(), 438, 640 + 2 * game_area::side(), 42}, 0, 0, 0, opacity);
    draw_menu_text("hm_16", 1, 320, 460, gt3r::text::HAlign::Center, kTextGray, opacity, words, 600);
}

// The B-spec display (display mode 1, panel layout 2: docs/formats/race_display.md "B-spec"): the place, laps, map, the lap's time
// and the race's time at mode 1's places; the tires and the fuel; the speed's small plate (❓ its place judged from the original's
// B-spec race); the help strip. The commands' panel is the monitor's movie (screen_race.cpp, update_panel).
void RaceHud::Impl::draw_bspec(const HudState& s, const std::string& help) {
    const float o = s.opacity;
    // The tire diagram and the fuel bar at the bottom left (the reduced form: L + 26 and L + 74, the bar ❓ its
    // height judged from the original's B-spec display).
    draw_tires(s, {0, 26, 431, 40, 68, 4, 1});
    draw_fuel(s, {0, 74, 427, 86, 11, 4, 1});
    // The speed's small plate over the help strip.
    const int R = 640, B = 431;
    draw_at(mph ? "remote_speed_mph" : "remote_speed_kmph", {0, R - 26, B, 82, 28, 13, 1}, kNeutral, o);
    draw_text(font("GT4meter", 100, 1), race::place_x({0, R - 59, B - 8, 0, 0, 13, 1}, true), float(B - 8), kEndsAtPen, kMeterBlue, o, speed_text(s));
    // The help strip (member 0x2DA0: 0, 480, 640 x 42, its bottom at the bottom). Select Car's name takes the help line's place
    // while it shows (❓ the two lines' blend judged from the original's pictures: the name alone on the strip).
    if (!s.help) return;
    if (s.strip_name_opacity <= 0) return draw_tooltip(help, o);
    fill({-game_area::side(), 438, 640 + 2 * game_area::side(), 42}, 0, 0, 0, o);
    draw_menu_text("hm_16", 1, 320, 460, gt3r::text::HAlign::Center, kTextGray, o * (1 - s.strip_name_opacity), help, 600);
    draw_menu_text("hm_16", 1, 320, 460, gt3r::text::HAlign::Center, kTextGray, o * s.strip_name_opacity, s.strip_name, 600);
}

} // namespace gt4r
