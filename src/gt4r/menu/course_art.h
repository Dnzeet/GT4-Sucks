#pragma once

// A mod course's pictures (docs/MODDING.md "A course's pictures"): what the game's pages, the online lobby and the replays
// show where a course of the disc has its logo, photo, map and thumbnail. The mod's own PNG files come first (`[pictures]` of
// its courses/<label>.ini: db::SpecDb::ModCourse); what it does not bring is made:
//   photo  the disc's photo of the course it starts from (`base`), else its map on a plain ground;
//   logo   the course's name in the menus' font (never the base's logo, which is another course's name);
//   map    the map of the course file (slot 33, "GTCM"), as the race display shows it;
//   thumb  the photo's middle.
// A mod course r_<label> beside a mod course <label> is its reverse and takes its pictures where it has none.

#include "formats/tex1.h"
#include "gt4r/base/types.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace gt4r::db {
class SpecDb;
}

namespace gt4r::menu {

// Spec II's Valencia: a course of the disc that Gran Turismo mode leaves out, so that its pages have no pictures of it
// (mod_course_lists.cpp adds it to the World Circuits).
inline constexpr const char* kLeftOutCourse = "tt_valencia";

enum class CoursePicture {
    Logo,     // piece/crs_logo: 170 x 60 at most, its own shape
    Mini,     // piece/crs_mini: 88 x 44
    Map,      // piece/crs_map: 180 x 180
    MapLarge, // piece/crs_map_l: 400 x 300
    Card,     // piece/crs_pict: 453 x 235 (the disc's are framed; a mod's is its photo)
    Wide,     // image/gtmode/course/img_<label>: 580 x 180
    Photo,    // image/arcade/crs, and the still of the course's movie: 640 x 448
};

struct CoursePicturePath {
    CoursePicture kind;
    std::string label;
};
// The picture a path of the menus names ("image/piece/crs_logo/<label>.png", "/piece/crs_logo/<label>.img"); none for any other.
std::optional<CoursePicturePath> course_picture_path(std::string_view path);

class CourseArt {
public:
    using Reader = std::function<std::optional<Bytes>(const std::string& path)>;
    // `db` must outlive it.
    CourseArt(db::SpecDb& db, Reader read) : db_(db), read_(std::move(read)) {}

    // A loaded mod course's picture; null for any other course. Kept: the pointer holds until the picture is asked for
    // kKept other pictures later. Its layout size is the size the disc's pictures of that kind have, its pixels may be more.
    // Of kLeftOutCourse, the pictures its page's packs lack: the disc's own logo and photo, and the map of its course file.
    std::shared_ptr<const gt3r::Tex1::Image> picture(CoursePicture kind, const std::string& label);
    // The same by a path (course_picture_path); null for any other path.
    std::shared_ptr<const gt3r::Tex1::Image> picture(std::string_view path);
    bool is_mod_course(const std::string& label);
    // Whether the mod itself brings a photo (then a course page shows it, not the base's movie).
    bool own_photo(const std::string& label);
    // The disc course whose movie a course page plays for a mod course without a photo of its own: its base; empty without one.
    std::string movie_of(const std::string& label);

private:
    static constexpr size_t kKept = 48;
    gt3r::Tex1::Image make(CoursePicture kind, const std::string& label);
    gt3r::Tex1::Image left_out(CoursePicture kind);
    gt3r::Tex1::Image photo(const std::string& label);
    gt3r::Tex1::Image map(const std::string& label);
    gt3r::Tex1::Image still(const std::string& disc_label);
    db::SpecDb& db_;
    Reader read_;
    struct Kept {
        std::shared_ptr<const gt3r::Tex1::Image> image;
        unsigned long long used = 0;
    };
    std::map<std::pair<int, std::string>, Kept> kept_;
    unsigned long long clock_ = 0;
};

// For the tests and the art's own use: `from`'s middle in the shape w : h; `from` made smaller to fit max_w x max_h (each pixel
// the mean of those under it, weighted by their alpha); a name in the fonts of a .fnt file (white, outlined), in one or two
// lines, empty when the file has no font to use or the name has a letter it lacks.
// `without_black_edges`: `from` without the black lines round its picture.
gt3r::Tex1::Image without_black_edges(const gt3r::Tex1::Image& from);
gt3r::Tex1::Image picture_middle(const gt3r::Tex1::Image& from, u32 w, u32 h);
gt3r::Tex1::Image picture_within(const gt3r::Tex1::Image& from, u32 max_w, u32 max_h);
gt3r::Tex1::Image name_picture(ByteSpan fnt, const std::string& name);

} // namespace gt4r::menu
