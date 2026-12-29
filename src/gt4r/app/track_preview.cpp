// A course's pictures and lap length (track_preview.h).

#include "gt4r/app/track_preview.h"

#include "gt4r/app/app.h"
#include "formats/gs_memory.h"
#include "formats/tex1.h"
#include "gt4r/formats/course/course_file.h"
#include "gt4r/race/race_display.h"
#include "video/field_layout.h"
#include "video/ipu.h"
#include "video/yuv.h"

#include "base/log.h"

#include <algorithm>
#include <cstring>
#include <set>
#include <vector>

namespace gt4r {

namespace {

// The labels a course's pictures may be filed under: its own, then its base course's (a reversed
// layout r_<name>, a 24-hour or test variant, the photo stages' ss_ names as they are).
std::vector<std::string> picture_labels(const std::string& label) {
    std::vector<std::string> out;
    std::set<std::string> seen;
    auto add = [&](std::string s) {
        while (!s.empty() && s[0] == '_') s.erase(0, 1);
        if (!s.empty() && seen.insert(s).second) out.push_back(s);
    };
    add(label);
    std::string base = label;
    while (!base.empty() && base[0] == '_') base.erase(0, 1);
    if (base.rfind("r_", 0) == 0) add(base.substr(2));
    if (base.size() > 2 && base.ends_with("24")) add(base.substr(0, base.size() - 2));
    for (const char* stem : {"testcourse_", "gymkhana_"})
        if (base.rfind(stem, 0) == 0) add(std::string(stem).substr(0, std::string(stem).size() - 1));
    if (base == "fisco_slalom") add("fisco_slalom_vdim");
    if (base == "montecarlo") add("montecrlo");
    return out;
}

// The course's own file (crs/<label>, with or without its leading underscore).
std::optional<Bytes> course_file(App& app, const std::string& label) {
    if (label.empty() || !app.vfs()) return std::nullopt;
    std::optional<Bytes> file = app.vfs()->read("crs/" + label);
    if (!file && label[0] != '_') file = app.vfs()->read("crs/_" + label);
    if (!file && label[0] == '_') file = app.vfs()->read("crs/" + label.substr(1));
    return file;
}

// A lap's length from the parsed course file's road section (slot 55, "RNW4" +0x14);
// 0 when the file does not give a plausible one.
float length_from(const course::CourseFile& cf, const Bytes& file) {
    const ByteSpan road = cf.section(file, course::kSlotRunway);
    if (road.size() < 0x18 || !gt3r::has_magic(road, "RNW4")) return 0;
    float length = 0;
    std::memcpy(&length, road.data() + 0x14, 4);
    return length > 0 && length < 100000 ? length : 0;
}

} // namespace

TrackPreview::~TrackPreview() { forget(); }

void TrackPreview::follow_mods(App& app) {
    if (mods_ == app.mods_generation()) return;
    mods_ = app.mods_generation();
    forget();
}

void TrackPreview::forget() {
    for (auto& [label, e] : entries_)
        for (Pic* p : {&e.map, &e.photo, &e.thumb, &e.logo})
            if (p->texture) SDL_DestroyTexture(p->texture);
    entries_.clear(), lengths_.clear();
}

TrackPreview::Entry& TrackPreview::entry(App& app, const std::string& label) {
    follow_mods(app);
    Entry& e = entries_[label];
    e.used = ++clock_;
    if (e.tried || label.empty() || !app.vfs()) return e;
    e.tried = true;
    // Keep the cache bounded by evicting only the least recently used courses, a few at a
    // time. (Evicting everything once the cache grew past a size made every later course
    // re-read and re-decode its pictures from the disc on every frame: the strip's nine
    // thumbnails alone kept invalidating each other, collapsing the frame rate.)
    while (entries_.size() > 28) {
        auto oldest = entries_.end();
        for (auto it = entries_.begin(); it != entries_.end(); ++it)
            if (it->first != label && (oldest == entries_.end() || it->second.used < oldest->second.used))
                oldest = it;
        if (oldest == entries_.end()) break;
        for (Pic* p : {&oldest->second.map, &oldest->second.photo, &oldest->second.thumb,
                       &oldest->second.logo})
            if (p->texture) SDL_DestroyTexture(p->texture);
        entries_.erase(oldest);
    }
    auto make = [&](const gt3r::Tex1::Image& img) {
        Pic pic;
        // img.width/height are the texture's pixels (a texture pack's hi-res replacement);
        // img.layout_width/height are the disc size it stands in for. Keep both: SDL source
        // rects are in texture pixels, the shown shape is the layout's.
        if (!img.width || !img.height || img.rgba.size() < size_t(img.width) * img.height)
            return pic;
        pic.texture = SDL_CreateTexture(app.renderer(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                        int(img.width), int(img.height));
        if (!pic.texture) return Pic{};
        SDL_UpdateTexture(pic.texture, nullptr, img.rgba.data(), int(img.width) * 4);
        SDL_SetTextureBlendMode(pic.texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(pic.texture, SDL_SCALEMODE_LINEAR);
        pic.tex_w = int(img.width), pic.tex_h = int(img.height);
        pic.w = float(img.layout_width() ? img.layout_width() : img.width);
        pic.h = float(img.layout_height() ? img.layout_height() : img.height);
        return pic;
    };
    // A Tex1 picture file of the disc under any of the course's labels (piece/<folder>/<label>.img).
    auto disc_pic = [&](const char* folder) {
        for (const std::string& name : picture_labels(label)) {
            const std::optional<Bytes> file = app.vfs()->read("piece/" + std::string(folder) + "/" + name + ".img");
            if (!file || !gt3r::Tex1::is_tex1(*file)) continue;
            try {
                const gt3r::Tex1 set = gt3r::Tex1::parse(*file);
                if (set.textures.empty()) continue;
                gt3r::GsMemory gs;
                set.upload(*file, gs);
                if (Pic pic = make(set.decode(gs, 0)); pic.texture) return pic;
            } catch (const std::exception& ex) {
                LOG_WARN("Track preview: piece/%s/%s.img: %s", folder, name.c_str(), ex.what());
            }
        }
        return Pic{};
    };
    try {
        const std::optional<Bytes> file = course_file(app, label);
        if (file) {
            const course::CourseFile cf = course::CourseFile::parse(*file);
            if (const auto known = lengths_.find(label); known != lengths_.end())
                e.length_m = known->second;
            else
                lengths_[label] = e.length_m = length_from(cf, *file);
            const race::CourseMap map = race::CourseMap::parse(cf.section(*file, course::kSlotMiniMap));
            e.map = make(map.shown.width ? map.shown : map.image);
        } else if (const auto known = lengths_.find(label); known != lengths_.end()) {
            e.length_m = known->second;
        }
        // A mod course's pictures are its mod's, or made for it (menu/course_art.h).
        if (menu::CourseArt* art = app.course_art(); art && art->is_mod_course(label)) {
            const auto own = [&](menu::CoursePicture kind) {
                const auto img = art->picture(kind, label);
                return img ? make(*img) : Pic{};
            };
            if (e.map.texture) SDL_DestroyTexture(e.map.texture);
            e.map = own(menu::CoursePicture::Map), e.photo = own(menu::CoursePicture::Photo);
            e.thumb = own(menu::CoursePicture::Mini), e.logo = own(menu::CoursePicture::Logo);
            return e;
        }
        // The photo: the offline course page's own 640x448 still (course.ipic) first, else the
        // framed crs_pict card with its photo cropped out of the frame, else the mini photo.
        e.photo = still_pic(app, label);
        if (!e.photo.texture) {
            e.photo = disc_pic("crs_pict");
            if (e.photo.texture) {
                e.framed = true;
                // The photo sits at (9,62) sized 435x126 in the card's 453x235 layout;
                // the crop rect SDL takes is in texture pixels, so scale by the texture's
                // own size, not the layout's (they differ under a texture pack).
                if (e.photo.tex_w > 0 && e.photo.tex_h > 0) {
                    const float sx = float(e.photo.tex_w) / 453.0f;
                    const float sy = float(e.photo.tex_h) / 235.0f;
                    e.photo.src = {9 * sx, 62 * sy, 435 * sx, 126 * sy};
                }
            }
        }
        e.thumb = disc_pic("crs_mini");
        if (!e.photo.texture && e.thumb.texture) e.photo = e.thumb, e.thumb = Pic{};
        e.logo = disc_pic("crs_logo");
    } catch (const std::exception& ex) {
        LOG_WARN("Track preview: %s: %s", label.c_str(), ex.what());
    }
    return e;
}

TrackPreview::Info TrackPreview::info(App& app, const std::string& label) {
    Entry& e = entry(app, label);
    Info out;
    out.length_m = e.length_m;
    out.map = e.map.texture != nullptr;
    out.photo = e.photo.texture != nullptr;
    out.framed = e.framed;
    const auto dims = [](const Pic& p) {
        return PicDims{p.texture ? p.tex_w : 0, p.texture ? p.tex_h : 0,
                       p.texture ? p.w : 0.0f, p.texture ? p.h : 0.0f, p.src};
    };
    out.map_dims = dims(e.map);
    out.photo_dims = dims(e.photo);
    out.logo_dims = dims(e.logo);
    out.thumb_dims = dims(e.thumb);
    return out;
}

float TrackPreview::length_m(App& app, const std::string& label) {
    if (label.empty()) return 0;
    follow_mods(app);
    if (const auto known = lengths_.find(label); known != lengths_.end()) return known->second;
    // A course whose pictures were already read knows its length; don't re-read the file.
    if (const auto loaded = entries_.find(label);
        loaded != entries_.end() && loaded->second.tried)
        return lengths_[label] = loaded->second.length_m;
    if (!app.vfs()) return 0; // no disc yet: not a miss, don't cache it as one
    float length = 0;
    try {
        if (const std::optional<Bytes> file = course_file(app, label))
            length = length_from(course::CourseFile::parse(*file), *file);
    } catch (const std::exception& ex) {
        LOG_WARN("Track preview: length of %s: %s", label.c_str(), ex.what());
    }
    return lengths_[label] = length; // misses cached too, as 0
}

void TrackPreview::preload(App& app, const std::string& label) { (void)entry(app, label); }

bool TrackPreview::has_photo_file(App& app, const std::string& label) {
    if (!app.vfs()) return false;
    if (menu::CourseArt* art = app.course_art(); art && art->is_mod_course(label)) return true;
    load_stills(app);
    for (const std::string& name : picture_labels(label))
        if (still_at_.count(name)) return true;
    for (const char* folder : {"crs_pict", "crs_mini"})
        for (const std::string& name : picture_labels(label))
            if (app.vfs()->exists("piece/" + std::string(folder) + "/" + name + ".img")) return true;
    return false;
}

void TrackPreview::load_stills(App& app) {
    if (stills_read_ || !app.vfs()) return;
    stills_read_ = true;
    for (const char* path : {"mpeg/main/course.ipic", "mpeg/preview/course.ipic", "stream/course.ipic"}) {
        const std::optional<Bytes> file = app.vfs()->read(path);
        if (!file) continue;
        try {
            for (const gt3r::video::IpuArchiveEntry& e : gt3r::video::parse_ipua(*file))
                still_at_[e.name] = {e.offset, e.size};
            stills_ = *file;
            LOG_INFO("Track preview: %zu course stills from %s", still_at_.size(), path);
            return;
        } catch (const std::exception& ex) {
            LOG_WARN("Track preview: %s: %s", path, ex.what());
        }
    }
}

TrackPreview::Pic TrackPreview::still_pic(App& app, const std::string& label) {
    load_stills(app);
    for (const std::string& name : picture_labels(label)) {
        const auto at = still_at_.find(name);
        if (at == still_at_.end()) continue;
        const size_t offset = at->second.first, size = at->second.second;
        if (offset + size > stills_.size()) continue;
        try {
            gt3r::video::Frame frame =
                gt3r::video::decode_ipum(ByteSpan(stills_.data() + offset, size));
            // The stills hold two fields stacked; weave them into one picture, as the
            // offline page shows it.
            if (gt3r::video::seam_ratio(frame) > gt3r::video::FieldLayoutDetector::kSeamThreshold)
                frame = gt3r::video::weave_fields(frame);
            const std::vector<u32> rgba = gt3r::video::frame_to_rgba(frame);
            if (frame.width <= 0 || frame.height <= 0 ||
                rgba.size() < size_t(frame.width) * size_t(frame.height))
                continue;
            Pic pic;
            pic.texture = SDL_CreateTexture(app.renderer(), SDL_PIXELFORMAT_RGBA32,
                                            SDL_TEXTUREACCESS_STATIC, frame.width, frame.height);
            if (!pic.texture) return Pic{};
            SDL_UpdateTexture(pic.texture, nullptr, rgba.data(), frame.width * 4);
            SDL_SetTextureBlendMode(pic.texture, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(pic.texture, SDL_SCALEMODE_LINEAR);
            // A decoded still has no texture-pack replacement: pixels are its layout size.
            pic.tex_w = frame.width, pic.tex_h = frame.height;
            pic.w = float(frame.width), pic.h = float(frame.height);
            return pic;
        } catch (const std::exception& ex) {
            LOG_WARN("Track preview: course still %s: %s", name.c_str(), ex.what());
        }
    }
    return Pic{};
}

namespace {

// The part of `pic` shown, in texture pixels: its crop (clamped to the texture), or the
// whole texture. Never the layout size: under a texture pack the texture is larger than
// the layout, and a layout-sized source rect crops a zoomed corner of it. Empty when the
// picture has no usable texture.
SDL_FRect shown(const TrackPreview::Pic& pic) {
    if (!pic.texture || pic.tex_w <= 0 || pic.tex_h <= 0) return {};
    if (pic.src.w <= 0 || pic.src.h <= 0)
        return {0, 0, float(pic.tex_w), float(pic.tex_h)};
    SDL_FRect src = pic.src;
    src.x = std::clamp(src.x, 0.0f, float(pic.tex_w));
    src.y = std::clamp(src.y, 0.0f, float(pic.tex_h));
    src.w = std::min(src.w, float(pic.tex_w) - src.x);
    src.h = std::min(src.h, float(pic.tex_h) - src.y);
    return src.w > 0 && src.h > 0 ? src : SDL_FRect{};
}

// The shown part's size in layout units: the shape it is meant to appear with. This is
// the source rect scaled by layout/texture, so a texture pack's replacement (even one
// scaled non-uniformly) is shown at the disc's own aspect, as the game shows it.
void shown_layout(const TrackPreview::Pic& pic, const SDL_FRect& src, float& w, float& h) {
    w = pic.w > 0 && pic.tex_w > 0 ? src.w * pic.w / float(pic.tex_w) : src.w;
    h = pic.h > 0 && pic.tex_h > 0 ? src.h * pic.h / float(pic.tex_h) : src.h;
}

// `pic` fitted into `dst`, keeping its shape.
bool draw_fit(App& app, const TrackPreview::Pic& pic, const SDL_FRect& dst) {
    if (dst.w <= 0 || dst.h <= 0) return false;
    const SDL_FRect src = shown(pic);
    if (src.w <= 0 || src.h <= 0) return false;
    float lw = 0, lh = 0;
    shown_layout(pic, src, lw, lh);
    if (lw <= 0 || lh <= 0) return false;
    const float scale = std::min(dst.w / lw, dst.h / lh);
    const float w = lw * scale, h = lh * scale;
    const SDL_FRect at{dst.x + (dst.w - w) / 2, dst.y + (dst.h - h) / 2, w, h};
    SDL_RenderTexture(app.renderer(), pic.texture, &src, &at);
    return true;
}

// `pic` covering `dst`: scaled to fill, the overflow cropped away. The crop is chosen so
// the part kept has `dst`'s aspect in layout units, then expressed in texture pixels.
bool draw_cover(App& app, const TrackPreview::Pic& pic, const SDL_FRect& dst) {
    if (dst.w <= 0 || dst.h <= 0) return false;
    SDL_FRect src = shown(pic);
    if (src.w <= 0 || src.h <= 0) return false;
    float lw = 0, lh = 0;
    shown_layout(pic, src, lw, lh);
    if (lw <= 0 || lh <= 0) return false;
    const float want = dst.w / dst.h, have = lw / lh;
    if (have > want) {
        const float w = src.w * want / have;
        src.x += (src.w - w) / 2, src.w = w;
    } else if (have < want) {
        const float h = src.h * have / want;
        src.y += (src.h - h) / 2, src.h = h;
    }
    if (src.w <= 0 || src.h <= 0) return false;
    SDL_RenderTexture(app.renderer(), pic.texture, &src, &dst);
    return true;
}

} // namespace

bool TrackPreview::draw(App& app, const std::string& label, const SDL_FRect& dst) {
    return draw_fit(app, entry(app, label).map, dst);
}

bool TrackPreview::draw_photo(App& app, const std::string& label, const SDL_FRect& dst) {
    return draw_cover(app, entry(app, label).photo, dst);
}

bool TrackPreview::draw_thumb(App& app, const std::string& label, const SDL_FRect& dst) {
    Entry& e = entry(app, label);
    if (e.thumb.texture) return draw_cover(app, e.thumb, dst);
    if (e.photo.texture && !e.framed) return draw_cover(app, e.photo, dst);
    return draw_fit(app, e.logo, dst);
}

bool TrackPreview::draw_logo(App& app, const std::string& label, const SDL_FRect& dst) {
    return draw_fit(app, entry(app, label).logo, dst);
}

} // namespace gt4r
