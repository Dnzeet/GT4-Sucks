#include "gt4r/app/race_hud_gt7.h"

#include "gt4r/race/race_display.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace gt4r {

namespace {

constexpr float kPi = 3.14159265f;

// Text alignment flags matching race_hud.cpp.
constexpr int kEndsAtPen = 2, kCentered = 3, kMiddleOfLine = 12;

// GS colors (0xAABBGGRR, alpha 0x80 = opaque).
constexpr u32 kWhite = 0x80FFFFFFu;
constexpr u32 kSoftWhite = 0x80EBF0F8u;
constexpr u32 kMuted = 0x80C8D2E2u;
constexpr u32 kDark = 0x801C232Du;
constexpr u32 kGreen = 0x80A4F089u;

SDL_FPoint ui_pt(const Gt7HudContext& c, float x, float y) {
    return {(x + c.side) * c.scale, (y + c.top) * c.scale};
}

SDL_FRect ui_rect(const Gt7HudContext& c, float x, float y, float w, float h) {
    return {(x + c.side) * c.scale, (y + c.top) * c.scale, w * c.scale, h * c.scale};
}

SDL_Vertex vtx(const Gt7HudContext& c, float x, float y, u8 r, u8 g, u8 b, float a) {
    SDL_Vertex v{};
    v.position = ui_pt(c, x, y);
    v.color = {float(r) / 255.0f, float(g) / 255.0f, float(b) / 255.0f, std::clamp(a, 0.0f, 1.0f)};
    return v;
}

void push_quad(std::vector<SDL_Vertex>& out, const Gt7HudContext& c, float x0, float y0, float x1, float y1, float x2, float y2,
               float x3, float y3, u8 r, u8 g, u8 b, float a) {
    const SDL_Vertex p0 = vtx(c, x0, y0, r, g, b, a);
    const SDL_Vertex p1 = vtx(c, x1, y1, r, g, b, a);
    const SDL_Vertex p2 = vtx(c, x2, y2, r, g, b, a);
    const SDL_Vertex p3 = vtx(c, x3, y3, r, g, b, a);
    out.insert(out.end(), {p0, p1, p2, p0, p2, p3});
}

void draw_tris(const Gt7HudContext& c, const std::vector<SDL_Vertex>& v) {
    if (c.r && v.size() >= 3) SDL_RenderGeometry(c.r, nullptr, v.data(), int(v.size() / 3 * 3), nullptr, 0);
}

void fill_rect(const Gt7HudContext& c, float x, float y, float w, float h, u8 r, u8 g, u8 b, float a) {
    if (a <= 0 || w <= 0 || h <= 0) return;
    if (c.fill) {
        c.fill({x, y, w, h}, r, g, b, a);
        return;
    }
    std::vector<SDL_Vertex> v;
    push_quad(v, c, x, y, x + w, y, x + w, y + h, x, y + h, r, g, b, a);
    draw_tris(c, v);
}

void stroke_line(std::vector<SDL_Vertex>& out, const Gt7HudContext& c, float x0, float y0, float x1, float y1, float half_w, u8 r,
                 u8 g, u8 b, float a) {
    const float dx = x1 - x0, dy = y1 - y0;
    const float len = std::hypot(dx, dy);
    if (len < 1e-4f) return;
    const float nx = -dy / len * half_w, ny = dx / len * half_w;
    push_quad(out, c, x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, r, g, b, a);
}

void fill_circle(const Gt7HudContext& c, float cx, float cy, float radius, int segs, u8 r, u8 g, u8 b, float a) {
    if (a <= 0 || radius <= 0 || segs < 6) return;
    std::vector<SDL_Vertex> v;
    v.reserve(size_t(segs) * 3);
    const SDL_Vertex center = vtx(c, cx, cy, r, g, b, a);
    for (int i = 0; i < segs; ++i) {
        const float a0 = 2.0f * kPi * float(i) / float(segs);
        const float a1 = 2.0f * kPi * float(i + 1) / float(segs);
        v.push_back(center);
        v.push_back(vtx(c, cx + std::cos(a0) * radius, cy + std::sin(a0) * radius, r, g, b, a));
        v.push_back(vtx(c, cx + std::cos(a1) * radius, cy + std::sin(a1) * radius, r, g, b, a));
    }
    draw_tris(c, v);
}

void stroke_arc(std::vector<SDL_Vertex>& out, const Gt7HudContext& c, float cx, float cy, float r0, float r1, float a0, float a1,
                int segs, u8 r, u8 g, u8 b, float a) {
    if (a <= 0 || segs < 1) return;
    for (int i = 0; i < segs; ++i) {
        const float t0 = a0 + (a1 - a0) * float(i) / float(segs);
        const float t1 = a0 + (a1 - a0) * float(i + 1) / float(segs);
        const float c0 = std::cos(t0), s0 = std::sin(t0);
        const float c1 = std::cos(t1), s1 = std::sin(t1);
        push_quad(out, c, cx + c0 * r0, cy + s0 * r0, cx + c0 * r1, cy + s0 * r1, cx + c1 * r1, cy + s1 * r1, cx + c1 * r0,
                  cy + s1 * r0, r, g, b, a);
    }
}

void draw_top_left(const Gt7HudContext& c, const HudState& s) {
    if (!s.show_position && !s.show_lap) return;
    const float o = s.opacity;
    const float x = -c.side + 16.0f, y = 14.0f;

    // Soft feathered slate fade behind POS / LAP (no hard boxy rectangle).
    std::vector<SDL_Vertex> hdr;
    const SDL_Vertex h0 = vtx(c, x + 38.0f, y, 16, 22, 32, 0.34f * o);
    const SDL_Vertex h1 = vtx(c, x + 178.0f, y, 16, 22, 32, 0.0f);
    const SDL_Vertex h2 = vtx(c, x + 178.0f, y + 40.0f, 16, 22, 32, 0.0f);
    const SDL_Vertex h3 = vtx(c, x + 38.0f, y + 40.0f, 16, 22, 32, 0.34f * o);
    hdr.insert(hdr.end(), {h0, h1, h2, h0, h2, h3});
    draw_tris(c, hdr);

    if (s.show_position && !s.license) {
        // Signature crisp light-gray square for the player's position.
        fill_rect(c, x, y, 38, 40, 236, 240, 245, 0.94f * o);
        const std::string p_str = std::to_string(std::clamp(s.place, 0, 99));
        c.draw_text("FC_26", 84, 1, x + 19, y + 20, kCentered | kMiddleOfLine, kDark, o, p_str);

        c.draw_text("hm_16", 56, 1, x + 46, y + 13, 0, kSoftWhite, o * 0.88f, "POSITION");
        char tot[16];
        std::snprintf(tot, sizeof tot, "/ %d", std::max(1, int(s.cars.size())));
        c.draw_text("hn_20R", 76, 1, x + 46, y + 32, 0, kWhite, o, tot);
    }

    if (s.show_lap && !s.no_lap) {
        const float lx = s.license ? x + 12 : x + 110;
        if (s.license && s.cones_total > 0) {
            c.draw_text("hm_16", 56, 1, lx, y + 13, 0, kSoftWhite, o * 0.88f, "CONES");
            char buf[32];
            std::snprintf(buf, sizeof buf, "%d/%d", std::clamp(s.cones, 0, 999), s.cones_total);
            c.draw_text("hn_20R", 76, 1, lx, y + 32, 0, kWhite, o, buf);
        } else {
            c.draw_text("hm_16", 56, 1, lx, y + 13, 0, kSoftWhite, o * 0.88f, "LAP");
            char buf[32];
            if (s.laps > 0) std::snprintf(buf, sizeof buf, "%d/%d", std::clamp(s.lap, 0, 999), s.laps);
            else std::snprintf(buf, sizeof buf, "%d", std::clamp(s.lap, 0, 999));
            c.draw_text("hn_20R", 76, 1, lx, y + 32, 0, kWhite, o, buf);
        }
    }
}

void draw_top_center_timer(const Gt7HudContext& c, const HudState& s) {
    if (!s.show_time) return;
    const float o = s.opacity;
    const float w = 138, h = 22, x = 320.0f - w * 0.5f, y = 76.0f;
    fill_rect(c, x, y, w, h, 15, 22, 32, 0.45f * o);
    c.draw_text("hn_20R", 86, 1, 320.0f, y + 12.0f, kCentered | kMiddleOfLine, kWhite, o, race::format_lap_time(s.lap_ms));
}

void draw_lap_history_right(const Gt7HudContext& c, const HudState& s) {
    if (!s.show_time || s.license) return;
    const float o = s.opacity;
    const float rx = 640.0f + c.side - 18.0f;
    const float x = rx - 88.0f, y = 176.0f;

    auto row = [&](float ry, int num, s64 ms, u32 col) {
        if (num <= 0) return;
        fill_rect(c, x, ry, 15, 15, 240, 244, 248, 0.88f * o);
        c.draw_text("hm_16", 60, 1, x + 7.5f, ry + 8.0f, kCentered | kMiddleOfLine, kDark, o, std::to_string(num));
        if (ms > 0) c.draw_text("hn_20R", 64, 1, x + 20.0f, ry + 8.5f, kMiddleOfLine, col, o, race::format_lap_time(ms));
    };

    if (s.total_display && s.total_ms > 0) {
        c.draw_text("hm_16", 52, 1, rx, y - 5, kEndsAtPen, kMuted, o, "TOTAL");
        c.draw_text("hn_20R", 66, 1, rx, y + 9, kEndsAtPen, kWhite, o, race::format_total_time(s.total_ms));
        if (s.best_ms > 0) row(y + 18, std::max(1, s.lap - 1), s.best_ms, kGreen);
        return;
    }

    if (s.last_ms > 0) row(y, std::max(1, s.lap - 1), s.last_ms, kWhite);
    if (s.best_ms > 0) {
        fill_rect(c, x, y + 18, 15, 15, 137, 240, 164, 0.90f * o);
        c.draw_text("hm_16", 58, 1, x + 7.5f, y + 26.0f, kCentered | kMiddleOfLine, kDark, o, "B");
        c.draw_text("hn_20R", 64, 1, x + 20.0f, y + 26.5f, kMiddleOfLine, kGreen, o, race::format_lap_time(s.best_ms));
    }
}

void draw_top_right_map(const Gt7HudContext& c, const HudState& s) {
    if (!s.show_map || !c.map_texture || !c.map || !c.map->valid()) return;
    const float o = s.opacity;
    const float mw = float(c.map->image.width), mh = float(c.map->image.height);
    if (!(mw > 0) || !(mh > 0)) return;
    const float box = 92.0f;
    const float k = box / std::max(mw, mh);
    const float w = mw * k, h = mh * k;
    const float x = 640.0f + c.side - 18.0f - w, y = 16.0f;

    SDL_SetTextureColorMod(c.map_texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(c.map_texture, u8(std::clamp(o, 0.0f, 1.0f) * 235.0f));
    const SDL_FRect dst = ui_rect(c, x, y, w, h);
    SDL_RenderTexture(c.r, c.map_texture, nullptr, &dst);

    for (size_t i = 1; i < s.cars.size(); ++i) {
        float mx = 0, my = 0;
        c.map->map(s.cars[i].x, s.cars[i].z, mx, my);
        fill_circle(c, x + mx * k, y + my * k, 2.4f, 10, 120, 200, 255, o);
    }
    if (!s.cars.empty()) {
        float mx = 0, my = 0;
        c.map->map(s.cars[0].x, s.cars[0].z, mx, my);
        fill_circle(c, x + mx * k, y + my * k, 3.6f, 12, 255, 255, 255, o);
        fill_circle(c, x + mx * k, y + my * k, 2.6f, 12, 255, 58, 58, o);
    }
}

void draw_bottom_right_mfd(const Gt7HudContext& c, const HudState& s) {
    if (!s.show_map || !c.map_texture || !c.map || !c.map->valid() || s.cars.empty()) return;
    const float o = s.opacity;
    const float cx = 640.0f + c.side - 62.0f, cy = 420.0f, half = 34.0f;

    // Crosshair lines (minimalist, no heavy box).
    std::vector<SDL_Vertex> v;
    stroke_line(v, c, cx - half, cy, cx + half, cy, 0.5f, 255, 255, 255, 0.22f * o);
    stroke_line(v, c, cx, cy - half + 4, cx, cy + half - 4, 0.5f, 255, 255, 255, 0.22f * o);
    draw_tris(c, v);

    // Zoomed clip of the course map centered on the player.
    float pmx = 0, pmy = 0;
    c.map->map(s.cars[0].x, s.cars[0].z, pmx, pmy);
    const float zoom = 2.1f;
    const float mw = float(c.map->image.width), mh = float(c.map->image.height);
    const SDL_FRect clip_ui = ui_rect(c, cx - half, cy - half + 4, half * 2, (half - 4) * 2);
    const SDL_Rect clip_box{int(std::floor(clip_ui.x)), int(std::floor(clip_ui.y)), std::max(0, int(std::ceil(clip_ui.w))),
                            std::max(0, int(std::ceil(clip_ui.h)))};
    SDL_SetRenderClipRect(c.r, &clip_box);
    SDL_SetTextureColorMod(c.map_texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(c.map_texture, u8(std::clamp(o, 0.0f, 1.0f) * 230.0f));
    const SDL_FRect dst = ui_rect(c, cx - pmx * zoom, cy - pmy * zoom, mw * zoom, mh * zoom);
    SDL_RenderTexture(c.r, c.map_texture, nullptr, &dst);
    for (size_t i = 1; i < s.cars.size(); ++i) {
        float mx = 0, my = 0;
        c.map->map(s.cars[i].x, s.cars[i].z, mx, my);
        fill_circle(c, cx + (mx - pmx) * zoom, cy + (my - pmy) * zoom, 2.2f, 10, 90, 190, 255, o);
    }
    SDL_SetRenderClipRect(c.r, nullptr);

    // Player marker at center.
    fill_circle(c, cx, cy, 3.2f, 12, 255, 255, 255, o);
    fill_circle(c, cx, cy, 2.2f, 12, 255, 58, 58, o);

    c.draw_text("hm_16", 54, 1, cx, 461.0f, kCentered | kMiddleOfLine, kSoftWhite, o * 0.9f, "Track Map");
    for (int i = 0; i < 6; ++i)
        fill_circle(c, cx - 15.0f + float(i) * 6.0f, 471.0f, 1.2f, 8, 255, 255, 255, (i == 1 ? 0.95f : 0.32f) * o);
}

void draw_center_cluster(const Gt7HudContext& c, const HudState& s) {
    if (!s.show_gauges && !s.show_gear) return;
    const float o = s.opacity;
    const float cx = 320.0f, bot = 468.0f;
    const float topW = 166.0f, botW = 196.0f, h = 54.0f;
    const float topY = bot - h;

    // Trapezoid semi-transparent dock.
    std::vector<SDL_Vertex> bg;
    push_quad(bg, c, cx - topW * 0.5f, topY + 3.0f, cx + topW * 0.5f, topY + 3.0f, cx + botW * 0.5f, bot, cx - botW * 0.5f, bot,
              18, 20, 26, 0.58f * o);
    draw_tris(c, bg);

    // Continuous smooth sweeping GT7 RPM band across the top edge (not blocky LEDs).
    if (s.show_gauges) {
        const float max_rpm = std::max(1000.0f, s.rev_dial);
        const float rpm_frac = std::clamp(s.rpm / max_rpm, 0.0f, 1.0f);
        const float red_frac = std::clamp(s.red_line / max_rpm, 0.1f, 1.0f);
        constexpr int kSegs = 48;
        const float x_left = cx - (topW * 0.5f - 2.0f);
        const float span = topW - 4.0f;
        const auto arch_y = [&](float f) { return topY + 4.5f - std::sin(f * kPi) * 3.8f; };

        // Base unlit track ribbon + subtle redline tint on the right end.
        std::vector<SDL_Vertex> track;
        track.reserve(size_t(kSegs) * 6);
        for (int i = 0; i < kSegs; ++i) {
            const float f0 = float(i) / float(kSegs), f1 = float(i + 1) / float(kSegs);
            const float x0 = x_left + f0 * span, x1 = x_left + f1 * span;
            const float y0 = arch_y(f0), y1 = arch_y(f1);
            const bool red = f0 >= red_frac;
            push_quad(track, c, x0, y0, x1, y1, x1, y1 + 6.5f, x0, y0 + 6.5f, red ? 255 : 255, red ? 84 : 255, red ? 116 : 255,
                      (red ? 0.24f : 0.13f) * o);
        }
        draw_tris(c, track);

        // Active filled RPM ribbon: crisp off-white -> soft lavender/violet -> rose at redline.
        if (rpm_frac > 0.004f) {
            std::vector<SDL_Vertex> band;
            const int lit_segs = std::max(1, int(std::ceil(rpm_frac * float(kSegs))));
            band.reserve(size_t(lit_segs) * 6);
            const auto color_at = [&](float f, u8& r, u8& g, u8& b) {
                if (f >= red_frac) {
                    const float t = std::clamp((f - red_frac) / std::max(0.05f, 1.0f - red_frac), 0.0f, 1.0f);
                    r = 255;
                    g = u8(168.0f - 78.0f * t);
                    b = u8(224.0f - 84.0f * t);
                } else {
                    const float t = std::clamp(f / red_frac, 0.0f, 1.0f);
                    r = u8(236.0f - 10.0f * t);
                    g = u8(240.0f - 84.0f * t);
                    b = u8(250.0f - 2.0f * t);
                }
            };
            for (int i = 0; i < lit_segs; ++i) {
                const float f0 = float(i) / float(kSegs);
                const float f1 = std::min(rpm_frac, float(i + 1) / float(kSegs));
                if (f1 <= f0) break;
                const float x0 = x_left + f0 * span, x1 = x_left + f1 * span;
                const float y0 = arch_y(f0), y1 = arch_y(f1);
                u8 r0, g0, b0, r1, g1, b1;
                color_at(f0, r0, g0, b0);
                color_at(f1, r1, g1, b1);
                const SDL_Vertex p0 = vtx(c, x0, y0, r0, g0, b0, 0.94f * o);
                const SDL_Vertex p1 = vtx(c, x1, y1, r1, g1, b1, 0.94f * o);
                const SDL_Vertex p2 = vtx(c, x1, y1 + 6.5f, r1, g1, b1, 0.88f * o);
                const SDL_Vertex p3 = vtx(c, x0, y0 + 6.5f, r0, g0, b0, 0.88f * o);
                band.insert(band.end(), {p0, p1, p2, p0, p2, p3});
            }
            draw_tris(c, band);
        }

        // Delicate 1px hairline tick marks along the lower edge of the RPM band.
        std::vector<SDL_Vertex> ticks;
        const int tick_count = std::clamp(int(std::lround(max_rpm / 1000.0f)), 6, 12);
        for (int i = 1; i < tick_count; ++i) {
            const float f = float(i) / float(tick_count);
            const float tx = x_left + f * span;
            const float ty = arch_y(f) + 6.5f;
            const float th = (i % 2 == 0) ? 3.5f : 2.0f;
            push_quad(ticks, c, tx - 0.35f, ty - 6.5f, tx + 0.35f, ty - 6.5f, tx + 0.35f, ty + th, tx - 0.35f, ty + th, 20, 22, 28,
                      0.45f * o);
        }
        draw_tris(c, ticks);

        // Two subtle shift-light indicators centered just above the arch.
        if (s.show_shift_lamp) {
            const bool blink = s.shift_lamp && std::fmod(s.time, 0.16) < 0.08;
            const float a = blink ? o : 0.20f * o;
            fill_rect(c, cx - 4.2f, topY - 4.8f, 2.4f, 2.4f, 255, 58, 68, a);
            fill_rect(c, cx + 1.8f, topY - 4.8f, 2.4f, 2.4f, 255, 58, 68, a);
        }
    }

    // Vertical divider.
    fill_rect(c, cx - 0.5f, topY + 18.0f, 1.0f, 29.0f, 255, 255, 255, 0.30f * o);

    // Digital speed left of divider.
    if (s.show_gauges) {
        const int spd = int(std::lround(std::fabs(s.speed) * (c.mph ? 2.2369363f : 3.6f)));
        c.draw_text("FC_26", 88, 1, cx - 12.0f, bot - 16.0f, kEndsAtPen, kWhite, o, std::to_string(spd));
        c.draw_text("hm_16", 54, 1, cx - 14.0f, bot - 6.0f, kEndsAtPen, kSoftWhite, o * 0.85f, c.mph ? "mph" : "km/h");
    }

    // Gear digit right of divider + suggested gear badge.
    if (s.show_gear) {
        const std::string g_str = s.gear < 0 ? "R" : s.gear == 0 ? "N" : s.stepless ? "C" : std::to_string(std::clamp(s.gear, 1, 9));
        c.draw_text("FC_26", 104, 1, cx + 22.0f, bot - 15.0f, kCentered, kWhite, o * (s.clutch_closed ? 1.0f : 0.55f), g_str);
        c.draw_text("hm_16", 52, 1, cx + 22.0f, bot - 6.0f, kCentered, kSoftWhite, o * 0.8f, s.stepless ? "CVT" : "MT");

        if (s.suggested_gear > 0 && (!s.suggested_blink || std::fmod(s.time, 0.25) < 0.14)) {
            fill_rect(c, cx + 44.0f, bot - 36.0f, 19.0f, 21.0f, 218, 32, 46, 0.94f * o);
            c.draw_text("FC_26", 62, 1, cx + 53.5f, bot - 25.0f, kCentered | kMiddleOfLine, kWhite, o,
                        s.stepless ? "C" : std::to_string(std::clamp(s.suggested_gear, 1, 9)));
        }
    }
}

void draw_left_flank(const Gt7HudContext& c, const HudState& s) {
    const float o = s.opacity;
    const float cx = 320.0f, bot = 468.0f;

    // 1) Brake vertical bracket bar.
    if (s.show_pedals) {
        const float bx = cx - 114.0f, by = bot - 47.0f, bh = 44.0f;
        std::vector<SDL_Vertex> v;
        stroke_line(v, c, bx - 4, by, bx + 5, by, 0.7f, 255, 255, 255, 0.55f * o);
        stroke_line(v, c, bx + 5, by, bx + 5, by + bh, 0.7f, 255, 255, 255, 0.55f * o);
        stroke_line(v, c, bx - 4, by + bh, bx + 5, by + bh, 0.7f, 255, 255, 255, 0.55f * o);
        draw_tris(c, v);
        const float bf = bh * std::clamp(s.brake, 0.0f, 1.0f);
        if (bf > 0.5f) fill_rect(c, bx - 2.2f, by + bh - bf, 4.4f, bf, 244, 247, 252, 0.92f * o);
    }

    // 2) Semicircular fuel arc + odometer readout.
    if (s.show_fuel && s.fuel_on) {
        const float fx = cx - 178.0f, fy = bot - 22.0f, fr = 19.0f;
        std::vector<SDL_Vertex> v;
        const float a0 = kPi * 0.95f, a1 = kPi * 2.05f;
        stroke_arc(v, c, fx, fy, fr - 2.2f, fr + 1.2f, a0, a1, 18, 255, 255, 255, 0.25f * o);
        const float share = std::clamp(s.fuel, 0.0f, 1.0f);
        if (share > 0.01f) {
            const bool low = share < 0.2f;
            stroke_arc(v, c, fx, fy, fr - 2.2f, fr + 1.2f, a0, a0 + (a1 - a0) * share, 18, low ? 255 : 255, low ? 52 : 255,
                       low ? 64 : 255, 0.92f * o);
        }
        draw_tris(c, v);
        c.draw_text("hm_16", 50, 1, fx - fr - 4, fy + 3, kEndsAtPen, kSoftWhite, o * 0.85f, "E");
        c.draw_text("hm_16", 50, 1, fx + fr + 4, fy + 3, 0, kSoftWhite, o * 0.85f, "F");
        c.draw_text("hm_16", 46, 1, fx, fy + 1, kCentered, kSoftWhite, o * 0.78f, "FUEL");
    }
    if (s.show_odometer) {
        const float whole = s.odometer_m ? float(*s.odometer_m) / (c.mph ? 1609.344f : 1000.0f)
                                         : s.trip_m / (c.mph ? 1609.344f : 1000.0f);
        char odo[16];
        std::snprintf(odo, sizeof odo, "%08.1f", std::clamp(whole, 0.0f, 999999.9f));
        c.draw_text("hn_20R", 52, 1, cx - 178.0f, bot - 3.0f, kCentered, kSoftWhite, o * 0.88f, odo);
    }

    // 3) 4-wheel tire wear diagram (uses real HudState::tire_rgb[4]).
    if (s.show_tires && s.tires_on) {
        const float tx = cx - 246.0f, ty = bot - 47.0f;
        std::vector<SDL_Vertex> v;
        stroke_line(v, c, tx + 6, ty + 2, tx, ty + 2, 0.6f, 255, 255, 255, 0.45f * o);
        stroke_line(v, c, tx, ty + 2, tx, ty + 44, 0.6f, 255, 255, 255, 0.45f * o);
        stroke_line(v, c, tx, ty + 44, tx + 6, ty + 44, 0.6f, 255, 255, 255, 0.45f * o);
        // Car outline
        stroke_line(v, c, tx + 16, ty + 11, tx + 30, ty + 11, 0.6f, 255, 255, 255, 0.45f * o);
        stroke_line(v, c, tx + 30, ty + 11, tx + 30, ty + 35, 0.6f, 255, 255, 255, 0.45f * o);
        stroke_line(v, c, tx + 30, ty + 35, tx + 16, ty + 35, 0.6f, 255, 255, 255, 0.45f * o);
        stroke_line(v, c, tx + 16, ty + 35, tx + 16, ty + 11, 0.6f, 255, 255, 255, 0.45f * o);
        draw_tris(c, v);

        static const float kWheel[4][2] = {{9, 9}, {32, 9}, {9, 27}, {32, 27}};
        for (int w = 0; w < 4; ++w) {
            const u32 col = s.tire_rgb[w];
            fill_rect(c, tx + kWheel[w][0], ty + kWheel[w][1], 5.0f, 11.5f, u8(col), u8(col >> 8), u8(col >> 16), o);
        }
    }
}

void draw_right_flank(const Gt7HudContext& c, const HudState& s) {
    const float o = s.opacity;
    const float cx = 320.0f, bot = 468.0f;

    // 1) Throttle vertical bracket bar.
    if (s.show_pedals) {
        const float tx = cx + 114.0f, ty = bot - 47.0f, th = 44.0f;
        std::vector<SDL_Vertex> v;
        stroke_line(v, c, tx + 4, ty, tx - 5, ty, 0.7f, 255, 255, 255, 0.55f * o);
        stroke_line(v, c, tx - 5, ty, tx - 5, ty + th, 0.7f, 255, 255, 255, 0.55f * o);
        stroke_line(v, c, tx + 4, ty + th, tx - 5, ty + th, 0.7f, 255, 255, 255, 0.55f * o);
        draw_tris(c, v);
        const float tf = th * std::clamp(s.throttle, 0.0f, 1.0f);
        if (tf > 0.5f) fill_rect(c, tx - 2.5f, ty + th - tf, 5.0f, tf, 255, 255, 255, 0.94f * o);
    }

    // 2) Circular assist/status icons (ASM / brake / oil from HudState::signs).
    if (s.show_signs) {
        static const char* kLabels[3] = {"ASM", "BRK", "OIL"};
        for (int i = 0; i < 3; ++i) {
            const float ix = cx + 138.0f + float(i / 2) * 18.0f;
            const float iy = bot - 36.0f + float(i % 2) * 18.0f;
            const int st = s.signs[size_t(i)];
            const bool blink = st == 3 && std::fmod(s.time, 0.2) < 0.1;
            const bool lit = st == 2 || blink;
            const bool dim = st == 1;
            std::vector<SDL_Vertex> ring;
            stroke_arc(ring, c, ix, iy, 6.2f, 7.2f, 0.0f, 2.0f * kPi, 16, lit ? 255 : 255, lit ? 190 : 255, lit ? 20 : 255,
                       (lit ? 0.95f : dim ? 0.50f : 0.22f) * o);
            draw_tris(c, ring);
            c.draw_text("hm_16", 46, 1, ix, iy + 0.5f, kCentered | kMiddleOfLine, lit ? 0x8014BEFFu : kSoftWhite,
                        (lit ? 0.98f : dim ? 0.65f : 0.30f) * o, kLabels[i]);
        }
    }

    // 3) Circular boost / turbo gauge (x100 kPa) matching GT7.
    if (s.show_gauges && s.turbo) {
        const float gx = cx + 190.0f, gy = bot - 25.0f, gr = 20.0f;
        const float a0 = kPi * 0.72f, a1 = kPi * 2.28f;
        std::vector<SDL_Vertex> v;
        stroke_arc(v, c, gx, gy, gr - 1.1f, gr, a0, a1, 22, 255, 255, 255, 0.55f * o);
        for (int i = 0; i <= 12; ++i) {
            const float a = a0 + (a1 - a0) * float(i) / 12.0f;
            const float r0 = (i % 4 == 0) ? gr - 5.0f : gr - 3.0f;
            stroke_line(v, c, gx + std::cos(a) * r0, gy + std::sin(a) * r0, gx + std::cos(a) * gr, gy + std::sin(a) * gr, 0.5f,
                        255, 255, 255, 0.68f * o);
        }
        const float norm = std::clamp(s.boost / 2.4f, 0.0f, 1.0f);
        const float na = a0 + (a1 - a0) * norm;
        stroke_line(v, c, gx, gy, gx + std::cos(na) * (gr - 3.0f), gy + std::sin(na) * (gr - 3.0f), 0.95f, 255, 255, 255, 0.94f * o);
        draw_tris(c, v);
        fill_circle(c, gx, gy, 2.0f, 10, 255, 255, 255, o);
        c.draw_text("hm_16", 46, 1, gx, gy + 11.0f, kCentered | kMiddleOfLine, kSoftWhite, o * 0.85f, "x100");
        c.draw_text("hm_16", 44, 1, gx, gy + 19.0f, kCentered | kMiddleOfLine, kSoftWhite, o * 0.85f, "kPa");
    }
}

} // namespace

void draw_gt7_hud(const Gt7HudContext& ctx, const HudState& s) {
    if (!ctx.r) return;
    if (s.opacity <= 0) {
        if (ctx.draw_words) ctx.draw_words();
        return;
    }
    draw_top_left(ctx, s);
    draw_top_center_timer(ctx, s);
    draw_top_right_map(ctx, s);
    draw_lap_history_right(ctx, s);
    draw_left_flank(ctx, s);
    draw_right_flank(ctx, s);
    draw_center_cluster(ctx, s);
    draw_bottom_right_mfd(ctx, s);
    if (ctx.draw_words) ctx.draw_words();
}

} // namespace gt4r
