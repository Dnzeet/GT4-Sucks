#pragma once

// Embedded Eurostile Extended #2 Regular font renderer (via stb_truetype) for the
// built-in "GT7 Sucks" race display.

#include "gt4r/base/types.h"

#include <SDL3/SDL.h>

#include <cstddef>
#include <functional>
#include <string_view>

namespace gt4r {

class EurostileFont {
public:
    EurostileFont() = default;
    ~EurostileFont();

    EurostileFont(const EurostileFont&) = delete;
    EurostileFont& operator=(const EurostileFont&) = delete;

    bool init(SDL_Renderer* r, const u8* data, std::size_t size);
    void destroy();
    bool ready() const { return tex_ != nullptr; }

    // Canvas pixel width of `text` rendered at em-height `px`.
    float measure(float px, std::string_view text) const;

    // `align`: 0 = left, 1 = right, 2 = center.
    // `to_ui` maps canvas (x, y) coordinates to renderer UI coordinates.
    void draw(SDL_Renderer* r, float px, float x, float y, int align, const SDL_FColor& color, std::string_view text, float x_scale,
              float shadow, const std::function<SDL_FPoint(float, float)>& to_ui) const;

private:
    static constexpr int kFirstChar = 32;
    static constexpr int kCharCount = 95;
    static constexpr int kAtlasW = 1024;
    static constexpr int kAtlasH = 512;
    static constexpr float kBakePx = 48.0f;

    SDL_Texture* tex_ = nullptr;
    struct Glyph {
        u16 x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        float xoff = 0, yoff = 0, xadvance = 0;
    };
    Glyph glyphs_[kCharCount]{};
};

} // namespace gt4r
