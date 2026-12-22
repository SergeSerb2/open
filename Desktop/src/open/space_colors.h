#ifndef OPEN_SPACE_COLORS_H_
#define OPEN_SPACE_COLORS_H_

#include <optional>

#include "open/space_theme.h"

namespace open_desktop {

struct Space;

// The colors of a Space's theme, or null for a Space without one.
std::optional<space_theme::Colors> SpaceColors(const Space& space);

}  // namespace open_desktop

#endif  // OPEN_SPACE_COLORS_H_
