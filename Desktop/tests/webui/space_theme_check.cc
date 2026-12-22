// Prints the colors of sample Space themes as JSON for the pager flows, and
// checks the limits of space_theme.h over random 1-, 2-, and 3-stop themes
// and stop-by-stop blends.
#include <cstdio>
#include <random>

#include "../../src/open/space_theme.h"

using namespace open_desktop::space_theme;

int main() {
  std::mt19937 random(1);
  std::uniform_real_distribution<double> channel(0, 255), unit(0, 1);
  std::uniform_int_distribution<size_t> count_dist(1, 3);
  auto pick = [&]() -> Rgb {
    return {channel(random), channel(random), channel(random)};
  };
  auto theme = [&] {
    const std::array<Rgb, 3> colors = {pick(), pick(), pick()};
    return Resolve(colors, count_dist(random), unit(random), 0.25,
                   unit(random));
  };
  // Rounding to 8 bits can take each channel 0.5 past the exact limit.
  constexpr double kLight = kMinLightLuma - 1, kDark = kMaxDarkLuminance + .002;
  int checked = 0;
  for (int i = 0; i < 20000; ++i) {
    const Colors a = theme(), b = theme();
    for (int step = 0; step <= 20; ++step) {
      const Stops light = Blend(a.light, b.light, step / 20.);
      const Stops dark = Blend(a.dark, b.dark, step / 20.);
      for (size_t s = 0; s < 3; ++s, ++checked) {
        if (Luma(Unpack(light[s])) < kLight ||
            Luminance(Unpack(dark[s])) > kDark) {
          std::fprintf(stderr, "limit broken: %06x %06x step %d stop %zu\n",
                       light[s], dark[s], step, s);
          return 1;
        }
      }
    }
  }
  std::fprintf(stderr, "%d stop blends inside the limits\n", checked);
  constexpr Rgb kSamples[] = {
      {229, 57, 53}, {251, 192, 45}, {67, 160, 71},  {0, 172, 193},
      {30, 136, 229}, {142, 36, 170}, {240, 98, 146}, {120, 120, 120},
      {255, 255, 0}, {0, 0, 255},    {0, 0, 0},
  };
  std::puts("[");
  for (const auto& color : kSamples) {
    const Colors c = Resolve(color, 0.6, 0.3);
    std::printf("  {\"light\":[%u,%u,%u],\"dark\":[%u,%u,%u],"
                "\"accentLight\":%u,\"accentDark\":%u,\"texture\":%.2f}%s\n",
                c.light[0], c.light[1], c.light[2], c.dark[0], c.dark[1],
                c.dark[2], c.accent_light, c.accent_dark, c.texture,
                &color == std::end(kSamples) - 1 ? "" : ",");
  }
  std::puts("]");
}
