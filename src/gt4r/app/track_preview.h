#pragma once

// A course's pictures and lap length for the app's own pages (the online lobby's course select,
// its COURSE card and View track page), read from the disc: the race display's own course map
// (the course file crs/<label>, slot 33 "GTCM", race::CourseMap), the road's lap length (slot 55,
// "RNW4" +0x14), the course's photo (the offline course page's own 640x448 still from
// mpeg/main/course.ipic, else piece/crs_pict/<label>.img, a framed card whose photo is cropped
// out, else the small photo piece/crs_mini/<label>.img), its thumbnail (crs_mini, else the logo)
// and its logo (piece/crs_logo/<label>.img). Reversed and variant layouts fall back to their base
// course's pictures. Each course is read once and kept; the disc is only read.

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

struct SDL_Texture;

namespace gt4r {

class App;

class TrackPreview {
public:
    TrackPreview() = default;
    TrackPreview(const TrackPreview&) = delete;
    TrackPreview& operator=(const TrackPreview&) = delete;
    ~TrackPreview();

    // A picture's two sizes: the texture's own pixels (a texture pack's replacement can be
    // far larger) and the disc layout size it is meant to be shown at. They differ exactly
    // when a texture pack supplied the picture, which is what an audit wants to see.
    struct PicDims {
        int tex_w = 0, tex_h = 0;          // texture pixels (0 = no picture)
        float layout_w = 0, layout_h = 0;  // disc layout size
        SDL_FRect src{};                   // part shown, in texture pixels; empty = whole texture
    };
    struct Info {
        float length_m = 0; // a lap's length, 0 when the course file does not give it
        bool map = false;   // the map picture was read
        bool photo = false; // a photo of the course was read (still, pict or mini)
        bool framed = false; // the photo is the framed crs_pict card (its logo is baked in)
        PicDims map_dims, photo_dims, logo_dims, thumb_dims;
    };
    // The course's figures, read on first ask.
    Info info(App& app, const std::string& label);
    // A lap's length in metres (0 when unknown), read from the course file's RNW4 section
    // only: no pictures are loaded, so sorting/filtering every course stays cheap. Cached,
    // misses included (as 0).
    float length_m(App& app, const std::string& label);
    // Read the course's pictures now (a neighbour of the highlighted one), drawing nothing.
    void preload(App& app, const std::string& label);
    // Whether the disc has a photo for the course (a course.ipic still, a pict or a mini).
    bool has_photo_file(App& app, const std::string& label);
    // The map picture fitted into `dst` (UI units), keeping its shape; false when there is none.
    bool draw(App& app, const std::string& label, const SDL_FRect& dst);
    // The course photo covering `dst` (cropped to fill, as the game's course pages show it);
    // false when the disc has no photo for the course.
    bool draw_photo(App& app, const std::string& label, const SDL_FRect& dst);
    // The course's thumbnail covering `dst` (its mini photo, else its logo fitted);
    // false when there is neither.
    bool draw_thumb(App& app, const std::string& label, const SDL_FRect& dst);
    // The course's logo fitted into `dst`, keeping its shape; false when there is none.
    bool draw_logo(App& app, const std::string& label, const SDL_FRect& dst);

    struct Pic {
        SDL_Texture* texture = nullptr;
        float w = 0, h = 0;       // the picture's layout size (the disc's own size for it)
        int tex_w = 0, tex_h = 0; // the texture's pixels: a texture pack's replacement is
                                  // larger than the layout size, and SDL source rects are
                                  // in these pixels, never in layout units
        SDL_FRect src{};          // the part shown, in texture pixels; empty = the whole texture
    };

private:
    // The mods changed (App::mods_generation): what was read before may be another course's, or missing no longer.
    void follow_mods(App& app);
    void forget();
    std::uint32_t mods_ = 0;
    struct Entry {
        Pic map, photo, thumb, logo;
        float length_m = 0;
        bool framed = false;
        bool tried = false;
        std::uint64_t used = 0; // last ask, for the cache's least-recently-used eviction
    };
    std::uint64_t clock_ = 0;
    Entry& entry(App& app, const std::string& label);
    // The offline course page's stills (mpeg/main/course.ipic), read once.
    void load_stills(App& app);
    Pic still_pic(App& app, const std::string& label);
    std::map<std::string, Entry> entries_;
    std::map<std::string, float> lengths_; // lap lengths by label, misses cached as 0
    bool stills_read_ = false;
    std::vector<std::uint8_t> stills_;
    std::map<std::string, std::pair<std::uint32_t, std::uint32_t>> still_at_; // name -> offset, size
};

} // namespace gt4r
