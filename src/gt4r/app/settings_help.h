#pragma once

#include <string_view>

namespace gt4r {

// A line about an option of Settings by its row's label, for the game's line of help; "" for one that needs none.
std::string_view settings_help(std::string_view label);

} // namespace gt4r
