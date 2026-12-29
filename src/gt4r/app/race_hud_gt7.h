#pragma once

// Modern Gran Turismo 7-style vector race HUD (experimental, selectable via [cameras] hud_style = gt7).
// Draws procedurally with SDL_RenderGeometry over the same 640 x 480 (+ wide margins) canvas as RaceHud.

#include "gt4r/app/race_hud.h"

#include <functional>
#include <string>

namespace gt4r {

struct Gt7HudContext {
    SDL_Renderer* r = nullptr;
    bool mph = false;
    float side = 0;  // game_area::side()
    float top = 0;   // game_area::top()
    float scale = 1; // game_area::scale()
    const race::CourseMap* map = nullptr;
    SDL_Texture* map_texture = nullptr;
    // Canvas-space helpers bridged from RaceHud::Impl (color is GS 0xAABBGGRR with 0x80 opaque).
    std::function<void(const char* font_name, float percent, int variant, float x, float y, int flags, u32 color, float opacity,
                       const std::string& text)>
        draw_text;
    std::function<void(const race::DisplayRect& at, u8 red, u8 green, u8 blue, float alpha)> fill;
    // Draws GT4's own center messages, event line, status line, and wrong-way sign on top.
    std::function<void()> draw_words;
};

void draw_gt7_hud(const Gt7HudContext& ctx, const HudState& s);

} // namespace gt4r
