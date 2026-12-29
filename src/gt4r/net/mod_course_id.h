#pragma once

// What tells two machines' mod courses apart (docs/specs/net.md "Mod courses"): a course of the disc is the same on every
// machine with that disc, a mod course is whatever each player's mods folder holds under its label. Everything of it a race
// uses goes into one SHA-256: the course file (its road, walls, start grid and scenery) and the drivers' file (the computer
// drivers' line) as the game reads them, a recipe's built from this disc; its database row (the surface, the most cars, the
// start); its weather. Its name and pictures do not.
// (Sending the course to a player who lacks it: net/mod_course_package.h.)

#include "gt4r/base/types.h"

#include <functional>
#include <optional>
#include <string>

namespace gt4r::db {
class SpecDb;
}

namespace gt4r::net {

// Lower-case hex, 64 characters; empty for a course of the disc, a label this machine does not know, or a file not read.
std::string mod_course_digest(db::SpecDb& db, const std::function<std::optional<Bytes>(const std::string& path)>& read, const std::string& label);

} // namespace gt4r::net
