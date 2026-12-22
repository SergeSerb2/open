#ifndef OPEN_SPACE_COLORS_H_
#define OPEN_SPACE_COLORS_H_

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "build/build_config.h"
#include "open/space_theme.h"

namespace open_desktop {

struct Space;

#if BUILDFLAG(IS_MAC)
inline constexpr double kMinSpaceOpacity = 0.3;
#else
inline constexpr double kMinSpaceOpacity = 0.25;
#endif

// Unresolved inputs from a Space's theme_json.
struct SpaceThemeSpec {
  // Primary color first, then up to two more in list order.
  std::array<space_theme::Rgb, 3> colors{};
  size_t count = 0;  // 1..3 when parsed from a valid theme.
  double opacity = 0.5;
  double texture = space_theme::kDefaultTexture;
  bool has_texture = false;
};

// Parses `theme_json` into up to three colors (primary first, then list order).
std::optional<SpaceThemeSpec> ParseSpaceTheme(std::string_view theme_json);

// Serializes 0..3 colors into the existing `theme_json` schema (empty when 0).
std::string SerializeSpaceTheme(const SpaceThemeSpec& spec);

// The colors of a Space's theme, or null for a Space without one.
std::optional<space_theme::Colors> SpaceColors(const Space& space);

// The theme of a Space with one color, 0xRRGGBB.
std::string SpaceTheme(uint32_t rgb);

}  // namespace open_desktop

#endif  // OPEN_SPACE_COLORS_H_
