// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from src/zen/boosts/nsZenBoostsColorFilter.cpp (a9b6d24f).

#ifndef OPEN_BOOST_COLOR_H_
#define OPEN_BOOST_COLOR_H_

#include <algorithm>
#include <cmath>
#include <numbers>
#include <tuple>

#include "third_party/blink/public/platform/web_common.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/color_conversions.h"

namespace blink {
class WebDocument;

// Transform resolved paint colors once, leaving layout, images and the page's
// CSSOM alone. Both accents share lightness and blend strength.
struct OpenBoostColor {
  float strength = 0;
  bool invert = false;
  float lightness = 0;
  float a = 0;
  float b = 0;
  float secondary_a = 0;
  float secondary_b = 0;

  OpenBoostColor(float hue,
                 float rotation,
                 float brightness,
                 float saturation,
                 float contrast,
                 bool smart_invert)
      : strength(1 - contrast), invert(smart_invert) {
    auto [r, g, blue] =
        gfx::HSLToSRGB(hue, 1 - saturation, .1f + .9f * brightness);
    auto [x, y, z] = gfx::SRGBToXYZD50(r, g, blue);
    std::tie(lightness, a, b) = gfx::XYZD50ToOklab(x, y, z);
    float angle = rotation * std::numbers::pi_v<float> / 180;
    secondary_a = a * std::cos(angle) - b * std::sin(angle);
    secondary_b = a * std::sin(angle) + b * std::cos(angle);
  }

  SkColor4f Apply(SkColor4f color) const {
    auto& [r, g, blue, alpha] = color;
    if (!alpha)
      return color;
    if (strength > 0) {
      auto [x, y, z] = gfx::SRGBToXYZD50(r, g, blue);
      auto [l, u, v] = gfx::XYZD50ToOklab(x, y, z);
      float half = std::clamp(.5f - strength * .45f, .05f, .5f);
      float t = std::clamp((l - .5f + half) / (2 * half), 0.f, 1.f);
      t = t * t * (3 - 2 * t);
      u = std::lerp(u, std::lerp(a, secondary_a, t), strength);
      v = std::lerp(v, std::lerp(b, secondary_b, t), strength);
      float delta = lightness - l;
      float angle = (delta > 0 ? -.25f : .25f) * strength * strength;
      l += delta * .5f * strength * strength;
      std::tie(x, y, z) =
          gfx::OklabToXYZD50(l, u * std::cos(angle) - v * std::sin(angle),
                             u * std::sin(angle) + v * std::cos(angle), false);
      std::tie(r, g, blue) = gfx::XYZD50ToSRGB(x, y, z);
    }
    r = std::clamp(r, 0.f, 1.f);
    g = std::clamp(g, 0.f, 1.f);
    blue = std::clamp(blue, 0.f, 1.f);
    if (invert) {
      float shift = 1 - std::max({r, g, blue}) - std::min({r, g, blue});
      r += shift;
      g += shift;
      blue += shift;
      if (54 * r + 183 * g + 19 * blue < 128) {
        constexpr float floor = 15.f / 255;
        r = std::lerp(floor, 1.f, r);
        g = std::lerp(floor, 1.f, g);
        blue = std::lerp(floor, 1.f, blue);
      }
    }
    return color;
  }
};

BLINK_EXPORT void SetOpenBoostColor(WebDocument document, OpenBoostColor color);

}  // namespace blink

#endif  // OPEN_BOOST_COLOR_H_
