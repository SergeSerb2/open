// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen, src/zen/spaces/ZenGradientGenerator.mjs (commit a9b6d24f):
// layerAlpha, compositeOverUnderlay, getAccentColorForUI and luminance.
//
// A Space theme becomes one opaque color for the light and one for the dark
// window scheme. The sidebar WebUI and the Views frame paint the same values.
// This header uses no Chromium types, so space_theme_check.cc can test the
// colors on any host.
#ifndef OPEN_SPACE_THEME_H_
#define OPEN_SPACE_THEME_H_

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace open_desktop::space_theme {

using Rgb = std::array<double, 3>;
using Stops = std::array<uint32_t, 3>;

// Default weave opacity when a Space theme omits `texture`.
inline constexpr double kDefaultTexture = 1.0;

struct Colors {
  // Three vertical stops (top, middle, bottom), 0xRRGGBB.
  // 1 color = same three times; 2 colors = first, their middle, second.
  Stops light;
  Stops dark;
  uint32_t accent_light;
  uint32_t accent_dark;
  double texture = kDefaultTexture;
};

// The roles that native views paint, for the light and the dark scheme. They
// are the native copy of tokens.css (brand/lift/tokens.py compares the two).
struct Role {
  uint32_t light;
  uint32_t dark;
};
// The window fill of a Space without a theme.
inline constexpr Role kGround = {0xf4ecdd, 0x141a29};
inline constexpr Role kSail = {0xfffcf5, 0x2f384c};
inline constexpr Role kInk = {0x231a12, 0xfbf3e4};
inline constexpr Role kSky = {0x155bb5, 0x86bcf7};

// Text does not change color with the Space: it is dark in the light scheme
// and light in the dark scheme, in the sidebar and in the native header.
// These limits keep that text at 4.5:1 or more. Both hold for every sRGB blend
// of two colors that meet them. The weighted sum of the encoded channels is
// linear in the blend and gives a lower bound of the luminance. Luminance is
// convex in the encoded channels, so a blend is never lighter than both ends.
inline constexpr double kMinLightLuma = 220;
inline constexpr double kMaxDarkLuminance = 0.0319;  // rgb(50 50 50)

inline double Luma(const Rgb& c) {
  return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
}

inline double Luminance(const Rgb& c) {
  Rgb linear;
  std::ranges::transform(c, linear.begin(), [](double v) {
    v /= 255;
    return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
  });
  return Luma(linear);
}

inline Rgb Mix(const Rgb& from, const Rgb& to, double t) {
  return {std::lerp(from[0], to[0], t), std::lerp(from[1], to[1], t),
          std::lerp(from[2], to[2], t)};
}

inline uint32_t Pack(const Rgb& c) {
  return static_cast<uint32_t>(std::lround(c[0])) << 16 |
         static_cast<uint32_t>(std::lround(c[1])) << 8 |
         static_cast<uint32_t>(std::lround(c[2]));
}

inline Rgb Unpack(uint32_t rgb) {
  return {double(rgb >> 16 & 0xff), double(rgb >> 8 & 0xff),
          double(rgb & 0xff)};
}

// The fill `t` of the way from one Space's color to the next one's.
inline uint32_t Blend(uint32_t from, uint32_t to, double t) {
  return Pack(Mix(Unpack(from), Unpack(to), t));
}

inline Stops Blend(const Stops& from, const Stops& to, double t) {
  return {Blend(from[0], to[0], t), Blend(from[1], to[1], t),
          Blend(from[2], to[2], t)};
}

// getAccentColorForUI: a light window needs a stronger, darker accent.
inline Rgb LightAccent(const Rgb& color) {
  const auto [low, high] = std::ranges::minmax(color);
  if (low == high)
    return color;
  const double l = (high + low) / 510;
  const double d = (high - low) / 255;
  const double s = d / (1 - std::abs(2 * l - 1));
  double h = high == color[0]   ? (color[1] - color[2]) / (high - low)
             : high == color[1] ? (color[2] - color[0]) / (high - low) + 2
                                : (color[0] - color[1]) / (high - low) + 4;
  h = std::fmod(h + 6, 6);
  const double lightness = l * 0.4 + 0.42 * 0.6;
  const double chroma =
      (1 - std::abs(2 * lightness - 1)) * std::min(1., s + 0.3);
  Rgb out;
  for (int i = 0; i < 3; ++i) {
    // Distance of the hue from this channel's peak (red 0, green 2, blue 4).
    const double k = std::abs(std::remainder(h - 2 * i, 6.));
    out[i] = 255 * (lightness - chroma / 2 +
                    chroma * std::clamp(2 - k, 0., 1.));
  }
  return out;
}

struct ResolvedStop {
  uint32_t light;
  uint32_t dark;
};

// `opacity` is the theme's intensity, 0.3 to 0.8 (0.25 on Windows and Linux).
inline ResolvedStop ResolveStop(const Rgb& color,
                                double opacity,
                                double min_opacity) {
  const double intensity =
      std::clamp((opacity - min_opacity) / (0.8 - min_opacity), 0., 1.);
  const double alpha = 0.2 + 0.68 * intensity * intensity;
  constexpr Rgb kWhite = {255, 255, 255};
  constexpr Rgb kDark = {19, 19, 19};

  Rgb light = Mix(kWhite, color, alpha);
  if (const double luma = Luma(light); luma < kMinLightLuma)
    light = Mix(light, kWhite, (kMinLightLuma - luma) / (255 - luma));

  Rgb dark = Mix(kDark, color, alpha);
  for (double t = alpha; Luminance(dark) > kMaxDarkLuminance; t *= 0.98)
    dark = Mix(kDark, color, t);

  return {Pack(light), Pack(dark)};
}

// Resolves 1 to 3 colors (primary first) into three vertical stops.
inline Colors Resolve(const std::array<Rgb, 3>& colors,
                      size_t count,
                      double opacity,
                      double min_opacity,
                      double texture = kDefaultTexture) {
  const ResolvedStop first = ResolveStop(colors[0], opacity, min_opacity);
  Stops light = {first.light, first.light, first.light};
  Stops dark = {first.dark, first.dark, first.dark};
  if (count == 2) {
    const ResolvedStop second = ResolveStop(colors[1], opacity, min_opacity);
    light = {first.light, Blend(first.light, second.light, 0.5), second.light};
    dark = {first.dark, Blend(first.dark, second.dark, 0.5), second.dark};
  } else if (count >= 3) {
    const ResolvedStop second = ResolveStop(colors[1], opacity, min_opacity);
    const ResolvedStop third = ResolveStop(colors[2], opacity, min_opacity);
    light = {first.light, second.light, third.light};
    dark = {first.dark, second.dark, third.dark};
  }
  return {light, dark, Pack(LightAccent(colors[0])), Pack(colors[0]),
          std::clamp(texture, 0., 1.)};
}

inline Colors Resolve(const Rgb& color,
                      double opacity,
                      double min_opacity,
                      double texture = kDefaultTexture) {
  return Resolve({color, color, color}, 1, opacity, min_opacity, texture);
}

}  // namespace open_desktop::space_theme

#endif  // OPEN_SPACE_THEME_H_
