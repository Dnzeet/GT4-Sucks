#include "gt4r/net/mod_course_package.h"

#include "gt4r/formats/course/ai_line.h"
#include "gt4r/formats/course/course_file.h"
#include "gt4r/formats/course/course_recipe.h"
#include "gt4r/formats/course/runway_gtrw.h"

#include "base/config.h"
#include "base/file.h"
#include "base/log.h"
#include "base/zstd.h"
#include "formats/course/course_weather.h"
#include "formats/png_reader.h"
#include "formats/png_writer.h"
#include "game/mod_package.h"
#include "net/protocol.h"
#include "vfs/vfs.h"

#include <SDL3/SDL_filesystem.h>

#include <algorithm>
#include <cstring>
#include <set>

namespace gt4r::net {

namespace {

constexpr char kMagic[8] = {'G', 'T', '4', 'C', 'R', 'S', '1', 0};
constexpr size_t kMaxIni = 64u << 10, kMaxPicture = 4u << 20, kMaxFiles = 40;
constexpr u32 kMaxPictureSide = 2048;
constexpr u32 kMaxUnpacked = kMaxCourseFiles + (64u << 10); // (the names and sizes with the files)

bool fail(std::string* error, const std::string& m) {
    if (error) *error = m;
    return false;
}
std::nullopt_t none(std::string* error, const std::string& m) { return fail(error, m), std::nullopt; }

gt3r::IniDocument read_ini(ByteSpan d) {
    gt3r::IniDocument ini = gt3r::IniDocument::parse(std::string_view(reinterpret_cast<const char*>(d.data()), d.size()));
    ini.drop_value_comments();
    return ini;
}

std::string ini_path(const std::string& label) { return "courses/" + label + ".ini"; }

bool good_label(const std::string& s) {
    return !s.empty() && s.size() <= 40 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// What an INI names: the files of the mod its recipe is made of (with the drivers' files that may lie beside them), its
// pictures, and the courses it takes parts of.
struct Named {
    std::vector<std::string> files, pictures, courses;
};
Named named_by(const gt3r::IniDocument& ini, const std::string& label) {
    Named out;
    const auto add = [](std::vector<std::string>& to, const std::string& s) {
        if (std::find(to.begin(), to.end(), s) == to.end()) to.push_back(s);
    };
    const auto source = [&](const std::string& v) {
        if (v.empty()) return;
        if (gt3r::course::recipe_value_is_file(v)) add(out.files, v), add(out.files, v + ".ad");
        else add(out.courses, v);
    };
    add(out.files, "files/crs/" + label), add(out.files, "files/crs/" + label + ".ad");
    source(ini.get("course", "base").value_or(""));
    if (const gt3r::IniDocument::Section* parts = ini.find("parts"))
        for (const auto& [key, value] : parts->entries) source(value);
    source(ini.get("conditions", "like").value_or(""));
    for (const char* key : {"photo", "logo", "map", "thumb"})
        if (const std::string v = ini.get("pictures", key).value_or(""); !v.empty()) add(out.pictures, v);
    return out;
}

bool good_picture(const std::string& path, ByteSpan data) {
    if (!gt3r::to_lower(path).ends_with(".png") || data.size() > kMaxPicture) return false;
    const auto size = gt3r::png_size(data);
    return size && size->first <= kMaxPictureSide && size->second <= kMaxPictureSide;
}

const Bytes* file_of(const CoursePackage& p, const std::string& path) {
    for (const auto& [name, data] : p.files)
        if (name == path) return &data;
    return nullptr;
}

} // namespace

std::optional<Bytes> build_course_package(db::SpecDb& db, const std::string& label, u32& size, std::string* error) {
    size = 0;
    const db::SpecDb::ModCourse* c = db.mod_course(label);
    if (!c || !c->loaded()) return none(error, label + " is not a mod course");
    if (!good_label(label)) return none(error, "its label is not of a-z, 0-9 and _ alone");
    const std::string root = c->file.substr(0, c->file.size() - ini_path(label).size() - 1);
    CoursePackage p;
    p.label = label;
    u64 total = 0;
    const auto add = [&](const std::string& path, Bytes data) {
        total += data.size();
        if (total >= kMaxCourseFiles) p.files.clear(); // (only its size matters now)
        else p.files.emplace_back(path, std::move(data));
    };
    std::optional<Bytes> text = gt3r::read_host_file(c->file);
    if (!text) return none(error, "its INI file is not read");
    if (text->size() > kMaxIni) return none(error, "its INI file is too large");
    // (A path out of the mod's folder is no file of it: SpecDb has logged and left out such a picture.)
    const auto file = [&root](const std::string& path) -> std::optional<Bytes> {
        try {
            return gt3r::read_mod_folder_file(root, path);
        } catch (const FormatError&) {
            return std::nullopt;
        }
    };
    const Named named = named_by(read_ini(*text), label);
    for (const std::string& other : named.courses)
        if (db.mod_course(other)) return none(error, "it takes parts of another mod's course, " + other);
    add(ini_path(label), std::move(*text));
    for (const std::string& path : named.files)
        if (std::optional<Bytes> d = file(path)) {
            if (!gt3r::game::safe_package_path(path)) return none(error, "its file '" + path + "' has a name that cannot be sent");
            add(path, std::move(*d));
        }
    // (A picture that cannot travel stays: the game makes one where it is missing.)
    for (const std::string& path : named.pictures) {
        std::optional<Bytes> d = file(path);
        if (!d) continue;
        if (gt3r::game::safe_package_path(path) && good_picture(path, *d)) add(path, std::move(*d));
        else LOG_WARN("Online: mod course %s: its picture %s is not sent (a PNG of at most 2048 x 2048 and 4 MB is)", label.c_str(), path.c_str());
    }
    size = u32(std::min<u64>(total, 0xFFFFFFFFu));
    if (total >= kMaxCourseFiles) return none(error, "its files are 32 MB or more");
    return serialize_course_package(p);
}

Bytes serialize_course_package(const CoursePackage& p) {
    gt3r::net::Writer raw;
    raw.str(p.label);
    raw.u8_(u8(p.files.size()));
    for (const auto& [path, data] : p.files) raw.str(path), raw.u32_(u32(data.size())), raw.bytes(data);
    gt3r::net::Writer w;
    w.bytes(ByteSpan(reinterpret_cast<const u8*>(kMagic), sizeof kMagic));
    w.u32_(u32(raw.data.size()));
    w.bytes(gt3r::deflate_zstd(raw.data, 9)); // (a lobby's channel through the relay server carries 32 KB a second)
    return std::move(w.data);
}

std::optional<CoursePackage> parse_course_package(ByteSpan blob, std::string* error) {
    if (blob.size() < sizeof kMagic + 4 || blob.size() > kMaxUnpacked + (1u << 20) || std::memcmp(blob.data(), kMagic, sizeof kMagic) != 0)
        return none(error, "not a course package");
    gt3r::net::Reader head(blob.subspan(sizeof kMagic));
    const u32 unpacked = head.u32_();
    if (unpacked == 0 || unpacked > kMaxUnpacked) return none(error, "its files are too large");
    Bytes raw;
    try {
        raw = gt3r::inflate_zstd(head.bytes(head.remaining()), unpacked);
    } catch (const std::exception& e) {
        return none(error, e.what());
    }
    gt3r::net::Reader r(raw);
    CoursePackage p;
    p.label = r.str();
    const size_t n = r.u8_();
    if (!r.ok() || n == 0 || n > kMaxFiles) return none(error, "a wrong count of files");
    std::set<std::string> seen;
    u64 total = 0;
    for (size_t i = 0; i < n; ++i) {
        std::string path = r.str();
        const u32 size = r.u32_();
        if (!r.ok() || size > r.remaining()) return none(error, "cut short");
        if (!gt3r::game::safe_package_path(path)) return none(error, "an unsafe path '" + path + "'");
        if (!seen.insert(gt3r::to_lower(path)).second) return none(error, "'" + path + "' twice");
        if ((total += size) >= kMaxCourseFiles) return none(error, "its files are 32 MB or more");
        const ByteSpan d = r.bytes(size);
        p.files.emplace_back(std::move(path), Bytes(d.begin(), d.end()));
    }
    if (!r.at_end()) return none(error, "more than its files");
    return p;
}

bool validate_course_package(const CoursePackage& p, db::SpecDb& db, const CourseReader& read, const std::string& expected_label, std::string* error) {
    if (p.label != expected_label) return fail(error, "it is " + p.label + ", not " + expected_label);
    if (!good_label(p.label)) return fail(error, "a label that is not of a-z, 0-9 and _ alone");
    const db::Labels* disc = db.labels("COURSE");
    if (!db.mod_course(p.label) && ((disc && disc->id(p.label)) || read("crs/" + p.label))) return fail(error, "the disc has a course " + p.label);
    const Bytes* text = file_of(p, ini_path(p.label));
    if (!text || text->size() > kMaxIni) return fail(error, "no INI file of the course");
    try {
        const gt3r::IniDocument ini = read_ini(*text);
        (void)gt3r::course::course_weather(ini);
        const Named named = named_by(ini, p.label);
        const auto in = [](const std::vector<std::string>& list, const std::string& s) { return std::find(list.begin(), list.end(), s) != list.end(); };
        for (const auto& [path, data] : p.files) {
            if (&data == text || in(named.files, path)) continue;
            if (!in(named.pictures, path)) return fail(error, "a file its INI does not name: " + path);
            if (!good_picture(path, data)) return fail(error, path + " is not a PNG of at most 2048 x 2048 and 4 MB");
            (void)gt3r::decode_png(data, kMaxPictureSide);
        }
        for (const std::string& other : named.courses)
            if (db.mod_course(other)) return fail(error, "it takes parts of a mod's course, " + other);
        // The course as this disc makes it, read as a race reads it.
        course::RecipeSources s;
        s.course = [&](const std::string& l) { return read("crs/" + l); };
        s.drivers = [&](const std::string& l) { return read("crs/" + l + ".ad"); };
        s.file = [&](const std::string& path) -> std::optional<Bytes> {
            const Bytes* d = file_of(p, path);
            return d ? std::optional<Bytes>(*d) : std::nullopt;
        };
        const Bytes made = course::build_course_recipe(ini, p.label, s);
        const course::CourseFile file = course::CourseFile::parse(made);
        const std::optional<course::Runway> road = course::course_road(file, made);
        if (!road || road->triangles.empty() || road->grid.empty() || !(road->length > 0)) return fail(error, "no road with a start grid");
        course::ModelOptions all;
        all.sky = all.course_line = all.environment = true, all.textures = false;
        (void)course::build_course_model(made, all, p.label);
        if (const std::optional<Bytes> ad = course::build_course_recipe_drivers(ini, p.label, s); ad && !ad->empty()) (void)course::AiData::parse(*ad);
    } catch (const std::exception& e) {
        return fail(error, e.what());
    }
    return true;
}

std::optional<std::string> install_course_package(const CoursePackage& p, const std::string& hash, const std::string& mods_dir, const std::string& name,
                                                  const std::string& from, std::string* error) {
    if (hash.size() < 12 || mods_dir.empty()) return none(error, "no folder for it");
    const std::string dir = mods_dir + (mods_dir.back() == '/' ? "" : "/") + "dl-" + hash.substr(0, 12);
    const auto clean = [](std::string s) {
        for (char& c : s)
            if (static_cast<unsigned char>(c) < 0x20 || c == '[' || c == ']' || c == '=' || c == ';' || c == '#') c = ' ';
        return s;
    };
    for (const auto& [path, data] : p.files) {
        if (!gt3r::game::safe_package_path(path)) return none(error, "an unsafe path");
        const std::string to = dir + "/" + path;
        if (!SDL_CreateDirectory(to.substr(0, to.find_last_of('/')).c_str())) return none(error, "cannot make its folder");
        Bytes ours; // (a picture: whatever else opens it reads only what our encoder wrote)
        if (gt3r::to_lower(path).ends_with(".png")) try {
                const gt3r::PngImage img = gt3r::decode_png(data, kMaxPictureSide);
                ours = gt3r::encode_png(img.width, img.height, img.rgba);
            } catch (const std::exception& e) {
                return none(error, path + ": " + e.what());
            }
        if (!gt3r::write_host_file(to, ours.empty() ? ByteSpan(data) : ByteSpan(ours))) return none(error, "cannot write " + to);
    }
    // (mod.ini last: a folder without it is no mod)
    const std::string ini = "[mod]\nname = " + clean(name) + " (downloaded)\nauthor = " + clean(from) + "\ndescription = Course from an online lobby. Package " + hash +
                            "\npriority = -100\n";
    if (!gt3r::write_host_file(dir + "/mod.ini", ByteSpan(reinterpret_cast<const u8*>(ini.data()), ini.size()))) return none(error, "cannot write mod.ini");
    return dir;
}

} // namespace gt4r::net
