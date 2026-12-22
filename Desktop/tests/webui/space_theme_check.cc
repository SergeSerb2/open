// Prints the colors of sample Space themes as JSON for the pager flows, and
// checks the limits of space_theme.h over random themes and blends.
#include <cstdio>
#include <random>

#include "../../src/open/space_theme.h"

using namespace open_desktop::space_theme;

int main() {
  std::mt19937 random(1);
  std::uniform_real_distribution<double> channel(0, 255), unit(0, 1);
  auto theme = [&] {
    return Resolve({channel(random), channel(random), channel(random)},
                   unit(random), 0.25);
  };
  // Rounding to 8 bits can take each channel 0.5 past the exact limit.
  constexpr double kLight = kMinLightLuma - 1, kDark = kMaxDarkLuminance + .002;
  int checked = 0;
  for (int i = 0; i < 20000; ++i) {
    const Colors a = theme(), b = theme();
    for (int step = 0; step <= 20; ++step, ++checked) {
      const Rgb light = Unpack(Blend(a.light, b.light, step / 20.));
      const Rgb dark = Unpack(Blend(a.dark, b.dark, step / 20.));
      if (Luma(light) < kLight || Luminance(dark) > kDark) {
        std::fprintf(stderr, "limit broken: %06x %06x step %d\n", Pack(light),
                     Pack(dark), step);
        return 1;
      }
    }
  }
  std::fprintf(stderr, "%d blends inside the limits\n", checked);
  constexpr Rgb kSamples[] = {
      {229, 57, 53}, {251, 192, 45}, {67, 160, 71},  {0, 172, 193},
      {30, 136, 229}, {142, 36, 170}, {240, 98, 146}, {120, 120, 120},
      {255, 255, 0}, {0, 0, 255},    {0, 0, 0},
  };
  std::puts("[");
  for (const auto& color : kSamples) {
    const Colors c = Resolve(color, 0.6, 0.3);
    std::printf("  {\"light\":%u,\"dark\":%u,\"accentLight\":%u,"
                "\"accentDark\":%u}%s\n",
                c.light, c.dark, c.accent_light, c.accent_dark,
                &color == std::end(kSamples) - 1 ? "" : ",");
  }
  std::puts("]");
}
