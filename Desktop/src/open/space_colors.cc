#include "open/space_colors.h"

#include <algorithm>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "open/tab_data.h"

namespace open_desktop {

std::optional<space_theme::Colors> SpaceColors(const Space& space) {
  if (space.theme_json.empty())
    return std::nullopt;
  const auto theme =
      base::JSONReader::ReadDict(space.theme_json, base::JSON_PARSE_RFC);
  const auto* colors = theme ? theme->FindList("gradientColors") : nullptr;
  if (!colors)
    return std::nullopt;
  for (const auto& color : *colors) {
    if (!color.is_dict() ||
        !color.GetDict().FindBool("isPrimary").value_or(false))
      continue;
    const auto* rgb = color.GetDict().FindList("c");
    if (!rgb || rgb->size() != 3 ||
        !std::ranges::all_of(*rgb, [](const auto& channel) {
          return channel.is_int() || channel.is_double();
        }))
      continue;
#if BUILDFLAG(IS_MAC)
    constexpr double kMinOpacity = 0.3;
#else
    constexpr double kMinOpacity = 0.25;
#endif
    space_theme::Rgb channels;
    std::ranges::transform(*rgb, channels.begin(), [](const auto& channel) {
      return std::clamp(channel.GetDouble(), 0., 255.);
    });
    return space_theme::Resolve(
        channels, theme->FindDouble("opacity").value_or(0.5), kMinOpacity);
  }
  return std::nullopt;
}

std::string SpaceTheme(uint32_t rgb) {
  auto color = base::DictValue().Set("isPrimary", true).Set(
      "c", base::ListValue()
               .Append(static_cast<int>(rgb >> 16 & 255))
               .Append(static_cast<int>(rgb >> 8 & 255))
               .Append(static_cast<int>(rgb & 255)));
  return base::WriteJson(
             base::DictValue().Set("gradientColors",
                                   base::ListValue().Append(std::move(color))))
      .value();
}

}  // namespace open_desktop
