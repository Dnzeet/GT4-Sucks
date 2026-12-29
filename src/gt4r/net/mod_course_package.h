#pragma once

// A mod course as the host of a lobby sends it to a player who lacks it (docs/specs/net.md "Mod courses"): the mod's own files
// for it alone, never what a recipe takes from the disc: courses/<label>.ini, the course file and drivers' file it brings, the
// files its recipe names and its pictures. zstd-packed, moved by the shared session by its SHA-256 as a mod car's package is
// (Session::offer_package); nothing is added to the protocol.
//
// It comes from another player, so before it is written it is checked (validate_course_package): the label the lobby named, no
// course of this disc; one INI that reads; its other files exactly the ones the INI can name, within the sizes below; the course
// it makes with this disc has a road, a start grid and scenery that read; PNG pictures of at most 2048 a side, written as our own
// encoding.

#include "gt4r/formats/db/specdb.h"

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gt4r::net {

// The course's files together, unpacked, must be under this to be sent.
inline constexpr u32 kMaxCourseFiles = 32u << 20;

struct CoursePackage {
    std::string label;
    std::vector<std::pair<std::string, Bytes>> files; // by their paths from the mod's folder, the INI first
};
using CourseReader = std::function<std::optional<Bytes>(const std::string& path)>;

// The package of a loaded mod course. `size`: its files together, set for a course too large as well. None (and `error`) for one
// too large, one that takes parts of another mod's course, or a file not read or of a name no package can carry.
std::optional<Bytes> build_course_package(db::SpecDb& db, const std::string& label, u32& size, std::string* error = nullptr);
Bytes serialize_course_package(const CoursePackage& p);
std::optional<CoursePackage> parse_course_package(ByteSpan blob, std::string* error = nullptr);
// `read`: this game's files (the disc with its mods), for the courses a recipe takes parts of.
bool validate_course_package(const CoursePackage& p, db::SpecDb& db, const CourseReader& read, const std::string& expected_label, std::string* error = nullptr);
// Written as the mod <mods_dir>/dl-<the hash's first 12 digits>, of the lowest priority; its folder, or none (and `error`).
std::optional<std::string> install_course_package(const CoursePackage& p, const std::string& hash, const std::string& mods_dir, const std::string& name,
                                                  const std::string& from, std::string* error = nullptr);

} // namespace gt4r::net
