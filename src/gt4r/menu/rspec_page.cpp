#include "gt4r/menu/rspec_page.h"

#include "gt4r/save/host_files.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string_view>
#include <utility>

namespace gt4r::menu_projects { // (CMakeLists.txt embeds them)
extern const unsigned char kRspecLayout[];
extern const std::size_t kRspecLayout_size;
extern const unsigned char kRspecScript[];
extern const std::size_t kRspecScript_size;
} // namespace gt4r::menu_projects

namespace gt4r::menu::rspec {

gt3r::Tex1::Image exit_picture(const gt3r::Tex1::Image& sign) {
    gt3r::Tex1::Image out = sign;
    const int w = int(sign.width), h = int(sign.height);
    if (w <= 0 || h <= 0 || sign.rgba.size() < size_t(w) * size_t(h)) return out;
    const auto part = [](u32 c, int shift) { return int(c >> shift & 0xff); };
    // The plate: where the sign is green (a texture pack's may be larger).
    int whole = 0, x0 = w, x1 = -1, y0 = h, y1 = -1;
    for (const u32 c : sign.rgba) whole = std::max(whole, part(c, 24));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (const u32 c = sign.rgba[size_t(y * w + x)]; part(c, 24) * 50 >= whole * 49 && part(c, 8) > part(c, 0) + 40)
                x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    const int tall = y1 - y0 + 1, in = std::max(1, tall * 5 / 22), rim = std::max(1, tall / 22);
    const float cx = float(x0 + x1 + 1) / 2, cy = float(y0 + y1 + 1) / 2, arm = float(tall) * 0.41f, half = float(tall) * 0.085f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const bool inside = x1 > x0 && y >= y0 + rim && y <= y1 - rim && x >= x0 + in && x <= x1 - in;
            const u32 c = sign.rgba[size_t(y * w + (inside ? x0 + in : x))]; // (each line of the plate is one color: the man goes)
            float cross = 0;
            if (inside) {
                const float dx = float(x) + 0.5f - cx, dy = float(y) + 0.5f - cy, u = std::abs(dx + dy) * 0.7071f, v = std::abs(dx - dy) * 0.7071f;
                const float away = std::min(std::max(u - arm, v - half), std::max(v - arm, u - half));
                cross = std::clamp(0.5f - away, 0.0f, 1.0f);
            }
            const auto mix = [cross](int from) { return u32(float(from) * (1 - cross) + 235.0f * cross + 0.5f); };
            out.rgba[size_t(y * w + x)] = mix(part(c, 8)) | mix(part(c, 0)) << 8 | mix(part(c, 16)) << 16 | (c & 0xff000000u);
        }
    return out;
}

FileReader reader(FileReader disc) {
    return [disc = std::move(disc)](const std::string& path) -> std::optional<Bytes> {
        namespace files = menu_projects;
        const std::string_view name = !path.empty() && path[0] == '/' ? std::string_view(path).substr(1) : std::string_view(path);
        const bool layout = name == "projects/rspec/rspec.mproject", code = name == "projects/rspec/rspec.adc";
        if (layout || code) {
            if (const char* folder = std::getenv("GT4R_MENU_PROJECTS"); folder && *folder)
                if (const std::optional<std::string> t = host::read_text(std::string(folder) + "/" + std::string(name.substr(9)))) return Bytes(t->begin(), t->end());
            if (layout) return Bytes(files::kRspecLayout, files::kRspecLayout + files::kRspecLayout_size);
            return Bytes(files::kRspecScript, files::kRspecScript + files::kRspecScript_size);
        }
        return disc ? disc(path) : std::nullopt;
    };
}

} // namespace gt4r::menu::rspec
