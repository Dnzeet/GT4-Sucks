#include "gt4r/menu/course_art.h"

#include "gt4r/formats/course/course_file.h"
#include "gt4r/formats/db/specdb.h"
#include "gt4r/menu/font.h"
#include "gt4r/menu/text_layout.h"
#include "gt4r/race/race_display.h"

#include "base/file.h"
#include "base/log.h"
#include "formats/gs_memory.h"
#include "formats/png_reader.h"
#include "video/field_layout.h"
#include "video/ipu.h"
#include "video/yuv.h"

#include <algorithm>
#include <cmath>

namespace gt4r::menu {

using Image = gt3r::Tex1::Image;

namespace {

constexpr u32 kPhotoW = 640, kPhotoH = 448;
constexpr u32 kMaxPng = 4096;                 // a side
constexpr u64 kMaxPngPixels = 4096ull * 2304; // (a 4K photo)

bool has(const Image& i) { return i.width && i.height && i.rgba.size() >= size_t(i.width) * i.height; }

Image blank(u32 w, u32 h, u32 color = 0) {
    Image i;
    i.width = w, i.height = h;
    i.rgba.assign(size_t(w) * h, color);
    return i;
}

// `from` over `to` with its left top at (x, y).
void lay_over(Image& to, const Image& from, int x, int y) {
    for (u32 sy = 0; sy < from.height; ++sy)
        for (u32 sx = 0; sx < from.width; ++sx) {
            const int tx = x + int(sx), ty = y + int(sy);
            if (tx < 0 || ty < 0 || tx >= int(to.width) || ty >= int(to.height)) continue;
            const u32 s = from.rgba[size_t(sy) * from.width + sx];
            u32& d = to.rgba[size_t(ty) * to.width + size_t(tx)];
            const u32 sa = s >> 24, da = d >> 24;
            if (!sa) continue;
            const u32 a = sa + da * (255 - sa) / 255;
            u32 v = a << 24;
            for (int c = 0; c < 24; c += 8) {
                const u32 sc = (s >> c) & 0xFF, dc = (d >> c) & 0xFF;
                v |= std::min(255u, (sc * sa + dc * da * (255 - sa) / 255) / std::max(1u, a)) << c;
            }
            d = v;
        }
}

// `from` at w x h: each pixel the mean of those under it by their alpha, or the nearest when it grows.
Image resampled(const Image& from, u32 w, u32 h) {
    if (from.width == w && from.height == h) return from;
    Image out = blank(w, h);
    for (u32 y = 0; y < h; ++y)
        for (u32 x = 0; x < w; ++x) {
            const u32 x0 = u32(u64(x) * from.width / w), x1 = std::max(x0 + 1, u32(u64(x + 1) * from.width / w));
            const u32 y0 = u32(u64(y) * from.height / h), y1 = std::max(y0 + 1, u32(u64(y + 1) * from.height / h));
            u64 sum[3] = {0, 0, 0}, alpha = 0, n = 0;
            for (u32 sy = y0; sy < y1 && sy < from.height; ++sy)
                for (u32 sx = x0; sx < x1 && sx < from.width; ++sx, ++n) {
                    const u32 p = from.rgba[size_t(sy) * from.width + sx], a = p >> 24;
                    alpha += a;
                    for (int c = 0; c < 3; ++c) sum[c] += u64((p >> (8 * c)) & 0xFF) * a;
                }
            u32 v = n ? u32(alpha / n) << 24 : 0;
            if (alpha)
                for (int c = 0; c < 3; ++c) v |= u32(sum[c] / alpha) << (8 * c);
            out.rgba[size_t(y) * w + x] = v;
        }
    return out;
}

// `i` shown at w x h, whatever its pixels.
Image shown_at(Image i, u32 w, u32 h) {
    i.original_width = std::max(1u, w), i.original_height = std::max(1u, h);
    return i;
}

// `i` in the middle of a clear w x h, as large as fits (never larger than `grow` times its size), drawn at `detail` pixels a unit.
Image centred(const Image& i, u32 w, u32 h, float grow, u32 detail) {
    const u32 cw = w * detail, ch = h * detail;
    const float scale = std::min({float(cw) / float(i.width), float(ch) / float(i.height), grow * float(detail)});
    const Image s = resampled(i, std::max(1u, u32(float(i.width) * scale)), std::max(1u, u32(float(i.height) * scale)));
    Image out = blank(cw, ch);
    lay_over(out, s, int(cw - s.width) / 2, int(ch - s.height) / 2);
    return shown_at(std::move(out), w, h);
}

Image own_png(const std::string& file) {
    Image out;
    if (file.empty()) return out;
    try {
        const std::optional<Bytes> data = gt3r::read_host_file(file);
        if (!data) throw FormatError("not read");
        gt3r::PngImage png = gt3r::decode_png(*data, kMaxPng, kMaxPngPixels);
        out.width = png.width, out.height = png.height, out.rgba = std::move(png.rgba);
    } catch (const std::exception& e) {
        LOG_WARN("Course picture %s: %s", file.c_str(), e.what());
        out = {};
    }
    return out;
}

} // namespace

Image without_black_edges(const Image& from) {
    if (!has(from)) return {};
    // A line of the frame: no more than one pixel in fifty is lighter than a movie's black.
    const auto black = [&](u32 first, u32 step, u32 count) {
        u32 light = 0;
        for (u32 k = 0; k < count; ++k) {
            const u32 c = from.rgba[size_t(first) + size_t(k) * step];
            light += std::max({c & 0xFF, c >> 8 & 0xFF, c >> 16 & 0xFF}) > 20;
        }
        return light * 50 <= count;
    };
    u32 top = 0, bottom = from.height, left = 0, right = from.width;
    while (top < bottom && black(top * from.width, 1, from.width)) ++top;
    while (bottom > top && black((bottom - 1) * from.width, 1, from.width)) --bottom;
    if (top == bottom) return from; // (all of it black)
    // (the columns over the picture's own rows)
    while (left < right && black(top * from.width + left, from.width, bottom - top)) ++left;
    while (right > left && black(top * from.width + right - 1, from.width, bottom - top)) --right;
    if (left == right) return from;
    Image out = blank(right - left, bottom - top);
    for (u32 y = 0; y < out.height; ++y) {
        const auto row = from.rgba.begin() + ptrdiff_t(size_t(top + y) * from.width + left);
        std::copy(row, row + ptrdiff_t(out.width), out.rgba.begin() + ptrdiff_t(size_t(y) * out.width));
    }
    return out;
}

Image picture_middle(const Image& from, u32 w, u32 h) {
    if (!has(from) || !w || !h) return {};
    Image out;
    out.width = std::max(1u, std::min(from.width, u32(u64(from.height) * w / h)));
    out.height = std::max(1u, std::min(from.height, u32(u64(from.width) * h / w)));
    const u32 left = (from.width - out.width) / 2, top = (from.height - out.height) / 2;
    out.rgba.reserve(size_t(out.width) * out.height);
    for (u32 y = 0; y < out.height; ++y) {
        const auto row = from.rgba.begin() + ptrdiff_t(size_t(top + y) * from.width + left);
        out.rgba.insert(out.rgba.end(), row, row + ptrdiff_t(out.width));
    }
    return out;
}

Image picture_within(const Image& from, u32 max_w, u32 max_h) {
    if (!has(from) || (from.width <= max_w && from.height <= max_h)) return from;
    const double s = std::min(double(max_w) / from.width, double(max_h) / from.height);
    return resampled(from, std::max(1u, u32(from.width * s)), std::max(1u, u32(from.height * s)));
}

Image name_picture(ByteSpan fnt, const std::string& name) {
    const gt3r::text::FontFile file = read_fonts(fnt);
    const std::map<std::string, FontSpacing> spacing = read_font_spacing(fnt);
    const std::u32string letters = decode_utf8(name);
    const gt3r::text::LatinFont* font = nullptr;
    for (const gt3r::text::LatinFont& f : file.fonts) {
        const bool all = std::all_of(letters.begin(), letters.end(), [&](char32_t c) { return c == U' ' || f.has(u32(c)); });
        if (!all || !f.has('A') || !f.has('a')) continue;
        // The course pages' own bold letters ("hb_24"), the largest of them: it is shown smaller. Another only without them.
        const auto rank = [](const gt3r::text::LatinFont& x) { return x.name.rfind("hb", 0) == 0 ? 2 : x.name.rfind("h", 0) == 0 ? 1 : 0; };
        if (!font || std::pair(rank(f), f.line_height) > std::pair(rank(*font), font->line_height)) font = &f;
    }
    if (!font || letters.empty()) return {};
    TextStyle style;
    style.font = font;
    if (const auto it = spacing.find(font->name); it != spacing.end()) style.spacing = it->second;
    std::string text;
    for (const char c : name) text += c == '%' ? "%%" : std::string(1, c); // (a mark of the layout's)
    // A long name in two lines, broken at the space nearest its middle.
    if (text.size() > 14) {
        size_t best = std::string::npos;
        for (size_t at = text.find(' '); at != std::string::npos; at = text.find(' ', at + 1))
            if (best == std::string::npos || std::abs(long(at) * 2 - long(text.size())) < std::abs(long(best) * 2 - long(text.size()))) best = at;
        if (best != std::string::npos) text[best] = '\n';
    }
    style.align = gt3r::text::HAlign::Center;
    const TextLayout lay = layout_menu_text(text, style, 0, 0);
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (const PlacedGlyph& g : lay.glyphs) {
        if (!g.font || !g.sw || !g.sh) continue;
        x0 = std::min(x0, g.x), y0 = std::min(y0, g.y), x1 = std::max(x1, g.x + g.w), y1 = std::max(y1, g.y + g.h);
    }
    if (x1 <= x0 || y1 <= y0 || x1 - x0 > 4096 || y1 - y0 > 512) return {};
    Image out = blank(u32(std::ceil(x1 - x0)) + 2, u32(std::ceil(y1 - y0)) + 2);
    for (const PlacedGlyph& g : lay.glyphs) {
        if (!g.font || !g.sw || !g.sh) continue;
        const Image& atlas = g.font->atlas[0]; // (outlined: it reads on any photo)
        Image cell = blank(g.sw, g.sh);
        for (u32 y = 0; y < g.sh; ++y)
            for (u32 x = 0; x < g.sw; ++x)
                if (g.sx + x < atlas.width && g.sy + y < atlas.height) cell.rgba[size_t(y) * g.sw + x] = atlas.rgba[size_t(g.sy + y) * atlas.width + g.sx + x];
        lay_over(out, cell, int(std::lround(g.x - x0)) + 1, int(std::lround(g.y - y0)) + 1);
    }
    return out;
}

std::optional<CoursePicturePath> course_picture_path(std::string_view path) {
    while (!path.empty() && path[0] == '/') path.remove_prefix(1);
    if (path.rfind("image/", 0) == 0) path.remove_prefix(6);
    if (path.size() < 5 || (!path.ends_with(".png") && !path.ends_with(".img"))) return std::nullopt;
    path.remove_suffix(4);
    static constexpr std::pair<std::string_view, CoursePicture> kinds[] = {
        {"piece/crs_logo/", CoursePicture::Logo},  {"piece/crs_mini/", CoursePicture::Mini},   {"piece/crs_map/", CoursePicture::Map},
        {"piece/crs_map_l/", CoursePicture::MapLarge}, {"piece/crs_pict/", CoursePicture::Card}, {"gtmode/course/img_", CoursePicture::Wide},
        {"arcade/crs/", CoursePicture::Photo},
    };
    for (const auto& [prefix, kind] : kinds)
        if (path.rfind(prefix, 0) == 0 && path.size() > prefix.size() && path.find('/', prefix.size()) == std::string_view::npos)
            return CoursePicturePath{kind, std::string(path.substr(prefix.size()))};
    return std::nullopt;
}

std::shared_ptr<const Image> CourseArt::picture(std::string_view path) {
    const std::optional<CoursePicturePath> p = course_picture_path(path);
    return p ? picture(p->kind, p->label) : nullptr;
}

std::shared_ptr<const Image> CourseArt::picture(CoursePicture kind, const std::string& label) {
    const auto key = std::pair{int(kind), label};
    if (const auto it = kept_.find(key); it != kept_.end()) {
        it->second.used = ++clock_;
        return it->second.image;
    }
    const bool mod = db_.mod_course(label) != nullptr;
    if (!mod && (label != kLeftOutCourse || (kind != CoursePicture::Logo && kind != CoursePicture::Wide && kind != CoursePicture::MapLarge))) return nullptr;
    std::shared_ptr<const Image> made;
    try {
        if (Image i = mod ? make(kind, label) : left_out(kind); has(i)) made = std::make_shared<const Image>(std::move(i));
    } catch (const std::exception& e) {
        LOG_WARN("Course picture of %s: %s", label.c_str(), e.what());
    }
    while (kept_.size() >= kKept)
        kept_.erase(std::min_element(kept_.begin(), kept_.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; }));
    kept_[key] = {made, ++clock_};
    return made;
}

// The forward course's of a reverse one (r_<label>).
static const db::SpecDb::ModCourse* forward_of(db::SpecDb& db, const std::string& label) {
    return label.rfind("r_", 0) == 0 ? db.mod_course(label.substr(2)) : nullptr;
}

bool CourseArt::is_mod_course(const std::string& label) { return db_.mod_course(label) != nullptr; }

bool CourseArt::own_photo(const std::string& label) {
    const db::SpecDb::ModCourse* c = db_.mod_course(label);
    const db::SpecDb::ModCourse* f = c ? forward_of(db_, label) : nullptr;
    return c && (!c->photo.empty() || (f && !f->photo.empty()));
}

std::string CourseArt::movie_of(const std::string& label) {
    const db::SpecDb::ModCourse* c = db_.mod_course(label);
    if (!c || own_photo(label)) return {};
    const std::string base = c->base;
    return base.rfind("r_", 0) == 0 ? base.substr(2) : base;
}

// The disc's photo of a course: its page's 640 x 448 still (mpeg/main/course.ipic).
Image CourseArt::still(const std::string& disc_label) {
    for (const char* path : {"mpeg/main/course.ipic", "mpeg/preview/course.ipic"}) {
        const std::optional<Bytes> file = read_(path);
        if (!file) continue;
        for (const gt3r::video::IpuArchiveEntry& e : gt3r::video::parse_ipua(*file)) {
            if (e.name != disc_label || size_t(e.offset) + e.size > file->size()) continue;
            gt3r::video::Frame frame = gt3r::video::decode_ipum(ByteSpan(*file).subspan(e.offset, e.size));
            if (gt3r::video::seam_ratio(frame) > gt3r::video::FieldLayoutDetector::kSeamThreshold) frame = gt3r::video::weave_fields(frame);
            Image out;
            out.rgba = gt3r::video::frame_to_rgba(frame);
            out.width = u32(std::max(0, int(frame.width))), out.height = u32(std::max(0, int(frame.height)));
            if (has(out)) return out;
        }
    }
    return {};
}

Image CourseArt::map(const std::string& label) {
    const db::SpecDb::ModCourse* c = db_.mod_course(label);
    if (!c) return {};
    if (Image own = own_png(c->map); has(own)) return own;
    if (const std::optional<Bytes> file = read_("crs/" + label)) {
        const course::CourseFile cf = course::CourseFile::parse(*file);
        race::CourseMap m = race::CourseMap::parse(cf.section(*file, course::kSlotMiniMap));
        if (has(m.image)) return std::move(m.image);
    }
    if (const db::SpecDb::ModCourse* f = forward_of(db_, label)) return map(f->label);
    return {};
}

// The photo, about kPhotoW x kPhotoH in shape or not: each kind takes its middle.
Image CourseArt::photo(const std::string& label) {
    const db::SpecDb::ModCourse* c = db_.mod_course(label);
    if (!c) return {};
    if (Image own = own_png(c->photo); has(own)) return own;
    if (const db::SpecDb::ModCourse* f = forward_of(db_, label); f && !f->photo.empty())
        if (Image own = own_png(f->photo); has(own)) return own;
    if (!c->base.empty())
        if (Image disc = still(c->base.rfind("r_", 0) == 0 ? c->base.substr(2) : c->base); has(disc)) return disc;
    // A plain ground, lighter to the top, with the map.
    Image out = blank(kPhotoW, kPhotoH);
    for (u32 y = 0; y < kPhotoH; ++y) {
        const float t = 1.0f - float(y) / float(kPhotoH);
        const u32 r = u32(18 + 30 * t), g = u32(24 + 40 * t), b = u32(36 + 56 * t);
        std::fill_n(out.rgba.begin() + ptrdiff_t(size_t(y) * kPhotoW), kPhotoW, 0xFF000000u | b << 16 | g << 8 | r);
    }
    if (const Image m = map(label); has(m)) {
        const Image s = centred(m, 360, 170, 2.0f, 1); // (inside the band every kind keeps)
        lay_over(out, s, int(kPhotoW - 360) / 2, int(kPhotoH - 170) / 2);
    }
    return out;
}

Image CourseArt::left_out(CoursePicture kind) {
    const std::string label = kLeftOutCourse;
    if (kind == CoursePicture::Wide) {
        const Image middle = picture_middle(without_black_edges(still(label)), 580, 180); // (its still has a black frame)
        return has(middle) ? shown_at(middle, 580, 180) : Image{};
    }
    if (kind == CoursePicture::MapLarge) {
        const std::optional<Bytes> file = read_("crs/" + label);
        if (!file) return {};
        const race::CourseMap m = race::CourseMap::parse(course::CourseFile::parse(*file).section(*file, course::kSlotMiniMap));
        return has(m.image) ? centred(m.image, 400, 300, 2.0f, 2) : Image{};
    }
    const std::optional<Bytes> file = read_("piece/crs_logo/" + label + ".img");
    if (!file || !gt3r::Tex1::is_tex1(*file)) return {};
    const gt3r::Tex1 set = gt3r::Tex1::parse(*file);
    if (set.textures.empty()) return {};
    gt3r::GsMemory gs;
    set.upload(*file, gs);
    return set.decode(gs, 0);
}

Image CourseArt::make(CoursePicture kind, const std::string& label) {
    const db::SpecDb::ModCourse* c = db_.mod_course(label);
    if (!c) return {};
    // The photo's middle at the size of a picture of the disc, up to three times its pixels.
    const auto cut = [&](const Image& from, u32 w, u32 h) {
        const Image middle = picture_middle(from, w, h);
        return has(middle) ? shown_at(picture_within(middle, w * 3, h * 3), w, h) : Image{};
    };
    switch (kind) {
    case CoursePicture::Logo: {
        Image logo = own_png(c->logo);
        if (!has(logo))
            if (const db::SpecDb::ModCourse* f = forward_of(db_, label)) logo = own_png(f->logo);
        if (!has(logo))
            for (const char* path : {"font/system.fnt", "font/menu.fnt"}) { // (hb_24 is in the first; menu.fnt has tr_30, with serifs)
                const std::optional<Bytes> font = read_(path);
                if (font) logo = name_picture(*font, c->name);
                if (font && !has(logo)) logo = name_picture(*font, c->label);
                if (has(logo)) break;
            }
        if (!has(logo)) return {};
        logo = picture_within(logo, 170 * 4, 60 * 4);
        const float s = std::min({170.0f / float(logo.width), 60.0f / float(logo.height), 1.0f});
        const u32 w = u32(std::lround(float(logo.width) * s)), h = u32(std::lround(float(logo.height) * s));
        return shown_at(std::move(logo), w, h);
    }
    case CoursePicture::Mini: {
        const Image own = own_png(c->thumb);
        return cut(has(own) ? own : photo(label), 88, 44);
    }
    case CoursePicture::Map: {
        const Image m = map(label);
        return has(m) ? centred(m, 180, 180, 1.0f, 2) : Image{};
    }
    case CoursePicture::MapLarge: {
        const Image m = map(label);
        return has(m) ? centred(m, 400, 300, 2.0f, 2) : Image{};
    }
    case CoursePicture::Card: return cut(photo(label), 453, 235);
    case CoursePicture::Wide: return cut(photo(label), 580, 180);
    case CoursePicture::Photo: return cut(photo(label), kPhotoW, kPhotoH);
    }
    return {};
}

} // namespace gt4r::menu
