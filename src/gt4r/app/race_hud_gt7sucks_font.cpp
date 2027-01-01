#include "gt4r/app/race_hud_gt7sucks_font.h"

#include "base/log.h"

#include <algorithm>
#include <vector>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

namespace gt4r {

EurostileFont::~EurostileFont() { destroy(); }

void EurostileFont::destroy() {
    if (tex_) SDL_DestroyTexture(tex_), tex_ = nullptr;
}

bool EurostileFont::init(SDL_Renderer* r, const u8* data, std::size_t size) {
    destroy();
    if (!r || !data || size == 0) return false;

    std::vector<u8> alpha(std::size_t(kAtlasW) * std::size_t(kAtlasH), 0);
    stbtt_bakedchar baked[kCharCount]{};
    const int res = stbtt_BakeFontBitmap(data, 0, kBakePx, alpha.data(), kAtlasW, kAtlasH, kFirstChar, kCharCount, baked);
    if (res <= 0) {
        LOG_WARN("GT7 Sucks HUD: failed to bake Eurostile font atlas (result %d)", res);
        return false;
    }

    for (int i = 0; i < kCharCount; ++i) {
        glyphs_[i].x0 = baked[i].x0;
        glyphs_[i].y0 = baked[i].y0;
        glyphs_[i].x1 = baked[i].x1;
        glyphs_[i].y1 = baked[i].y1;
        glyphs_[i].xoff = baked[i].xoff;
        glyphs_[i].yoff = baked[i].yoff;
        glyphs_[i].xadvance = baked[i].xadvance;
    }

    std::vector<u8> rgba(std::size_t(kAtlasW) * std::size_t(kAtlasH) * 4u, 255);
    for (std::size_t i = 0; i < alpha.size(); ++i) rgba[i * 4u + 3u] = alpha[i];

    tex_ = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, kAtlasW, kAtlasH);
    if (!tex_) {
        LOG_WARN("GT7 Sucks HUD: failed to create Eurostile font texture: %s", SDL_GetError());
        return false;
    }
    SDL_UpdateTexture(tex_, nullptr, rgba.data(), kAtlasW * 4);
    SDL_SetTextureBlendMode(tex_, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex_, SDL_SCALEMODE_LINEAR);
    return true;
}

float EurostileFont::measure(float px, std::string_view text) const {
    if (!tex_ || px <= 0) return 0;
    const float k = px / kBakePx;
    float w = 0;
    for (unsigned char ch : text) {
        if (ch < kFirstChar || ch >= kFirstChar + kCharCount) continue;
        w += glyphs_[ch - kFirstChar].xadvance * k;
    }
    return w;
}

void EurostileFont::draw(SDL_Renderer* r, float px, float x, float y, int align, const SDL_FColor& color, std::string_view text, float x_scale,
                         float shadow, const std::function<SDL_FPoint(float, float)>& to_ui) const {
    if (!tex_ || !r || px <= 0 || color.a <= 0 || text.empty()) return;
    const float k = px / kBakePx;
    const float total_w = measure(px, text) * x_scale;
    float start_x = x;
    if (align == 2) start_x = x - total_w * 0.5f;
    else if (align == 1) start_x = x - total_w;

    auto emit = [&](float ox, float oy, const SDL_FColor& c) {
        std::vector<SDL_Vertex> verts;
        verts.reserve(text.size() * 6u);
        float pen_x = start_x + ox;
        const float pen_y = y + oy;
        for (unsigned char ch : text) {
            if (ch < kFirstChar || ch >= kFirstChar + kCharCount) continue;
            const Glyph& g = glyphs_[ch - kFirstChar];
            const float gw = float(g.x1 - g.x0) * k * x_scale;
            const float gh = float(g.y1 - g.y0) * k;
            if (gw > 0 && gh > 0) {
                const float x0 = pen_x + g.xoff * k * x_scale;
                const float y0 = pen_y + g.yoff * k;
                const float x1 = x0 + gw;
                const float y1 = y0 + gh;
                const float u0 = float(g.x0) / float(kAtlasW);
                const float v0 = float(g.y0) / float(kAtlasH);
                const float u1 = float(g.x1) / float(kAtlasW);
                const float v1 = float(g.y1) / float(kAtlasH);
                const SDL_FPoint p0 = to_ui(x0, y0), p1 = to_ui(x1, y0), p2 = to_ui(x1, y1), p3 = to_ui(x0, y1);
                const SDL_Vertex v[4] = {{p0, c, {u0, v0}}, {p1, c, {u1, v0}}, {p2, c, {u1, v1}}, {p3, c, {u0, v1}}};
                verts.insert(verts.end(), {v[0], v[1], v[2], v[0], v[2], v[3]});
            }
            pen_x += g.xadvance * k * x_scale;
        }
        if (!verts.empty()) SDL_RenderGeometry(r, tex_, verts.data(), int(verts.size()), nullptr, 0);
    };

    if (shadow > 0) emit(shadow, shadow, {0, 0, 0, std::clamp(color.a * 0.75f, 0.0f, 1.0f)});
    emit(0, 0, color);
}

} // namespace gt4r
