#pragma once

// The R-Spec Menu and its pages as pages of the game's own menus (docs/specs/rspec-menu-pages.md): a menu project of ours
// (projects/rspec) that a menu::Runtime runs with the disc's pictures, fonts and sounds. What it shows and what the player does go
// through main::lobby (menu/lobby_page.h, which knows nothing of lobbies: texts, numbers and lists of rows by name).
//
//   LobbyPage view;                       // before the runtime, and outliving it
//   menu::Runtime rt(rspec::reader(disc_reader), config);
//   rt.boot(), view.show(first), view.install(rt), rt.start_project(rspec::kProject);
//   view.show(now), rt.update();          // each frame

#include "gt4r/menu/runtime.h"

#include "formats/tex1.h"

namespace gt4r::menu::rspec {

inline constexpr const char* kProject = "rspec";

// A row's kind (LobbyRow::state), as the script has them.
enum RowKind { kInfo, kAction, kChoice, kSlider, kHeading };

// The most the menu shows: groups of tiles, tiles a group; tabs over the rows, hints under them.
inline constexpr int kGroups = 3, kTiles = 5, kTabs = 10, kHints = 6;

// The menu's red sign, out of the program: the disc has the green one alone (kSignPicture, its running man), so its picture is made
// over from the player's own: red, a white cross in the man's place.
inline constexpr const char* kSignPicture = "image/labo/exit.png";
inline constexpr const char* kExitPicture = "image/rspec/exit.png";
gt3r::Tex1::Image exit_picture(const gt3r::Tex1::Image& sign);

// The disc's files, and the project's (from the folder $GT4R_MENU_PROJECTS when it has them: a script tried without a build).
FileReader reader(FileReader disc);

} // namespace gt4r::menu::rspec
