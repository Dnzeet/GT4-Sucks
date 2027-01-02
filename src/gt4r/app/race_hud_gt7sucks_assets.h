#pragma once

// Embedded assets for the built-in "GT7 Sucks" race display:
//   - Layout adapted from gt7-clean-hud-gt7font-v7.zip (gear numbers use Eurostile text)
//   - Font: Eurostile Extended #2 Regular.otf
//   - 29 HUD PNG textures

#include <cstddef>
#include <cstdint>
#include <span>

namespace gt4r::hud_gt7sucks_assets {

struct PictureBlob {
    const char* name;
    const std::uint8_t* data;
    std::size_t size;
};

extern const char kLayoutIni[];
extern const std::size_t kLayoutIniSize;

extern const std::uint8_t kFontEurostile[];
extern const std::size_t kFontEurostileSize;

extern const std::uint8_t kFontUi[];
extern const std::size_t kFontUiSize;

std::span<const PictureBlob> pictures();

} // namespace gt4r::hud_gt7sucks_assets
