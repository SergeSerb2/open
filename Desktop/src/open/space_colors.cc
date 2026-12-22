#include "open/space_colors.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "open/tab_data.h"

namespace open_desktop {

std::optional<SpaceThemeSpec> ParseSpaceTheme(std::string_view theme_json) {
  if (theme_json.empty())
    return std::nullopt;
  const auto theme =
      base::JSONReader::ReadDict(theme_json, base::JSON_PARSE_RFC);
  const auto* colors = theme ? theme->FindList("gradientColors") : nullptr;
  if (!colors)
    return std::nullopt;

  struct Entry {
    space_theme::Rgb rgb;
    bool primary;
  };
  std::vector<Entry> valid;
  for (const auto& color : *colors) {
    if (!color.is_dict())
      continue;
    const auto& dict = color.GetDict();
    const auto* rgb = dict.FindList("c");
    if (!rgb || rgb->size() != 3 ||
        !std::ranges::all_of(*rgb, [](const auto& channel) {
          return channel.is_int() || channel.is_double();
        })) {
      continue;
    }
    space_theme::Rgb channels;
    std::ranges::transform(*rgb, channels.begin(), [](const auto& channel) {
      return std::clamp(channel.GetDouble(), 0., 255.);
    });
    valid.push_back(
        {channels, dict.FindBool("isPrimary").value_or(false)});
  }
  if (valid.empty())
    return std::nullopt;

  // Primary color first, then remaining colors in list order, up to three.
  size_t primary_index = 0;
  for (size_t i = 0; i < valid.size(); ++i) {
    if (valid[i].primary) {
      primary_index = i;
      break;
    }
  }

  SpaceThemeSpec spec;
  spec.colors[0] = valid[primary_index].rgb;
  spec.count = 1;
  for (size_t i = 0; i < valid.size() && spec.count < 3; ++i) {
    if (i == primary_index)
      continue;
    spec.colors[spec.count++] = valid[i].rgb;
  }
  spec.opacity = theme->FindDouble("opacity").value_or(0.5);
  if (const auto texture = theme->FindDouble("texture")) {
    spec.texture = std::clamp(*texture, 0., 1.);
    spec.has_texture = true;
  }
  return spec;
}

std::string SerializeSpaceTheme(const SpaceThemeSpec& spec) {
  if (spec.count == 0)
    return {};
  const size_t count = std::min<size_t>(spec.count, 3);
  base::ListValue list;
  for (size_t i = 0; i < count; ++i) {
    base::ListValue rgb;
    for (size_t ch = 0; ch < 3; ++ch) {
      rgb.Append(static_cast<int>(
          std::lround(std::clamp(spec.colors[i][ch], 0., 255.))));
    }
    list.Append(base::DictValue()
                    .Set("isPrimary", i == 0)
                    .Set("c", std::move(rgb)));
  }
  auto dict =
      base::DictValue()
          .Set("type", "gradient")
          .Set("gradientColors", std::move(list))
          .Set("opacity", std::clamp(spec.opacity, kMinSpaceOpacity, 0.8));
  if (spec.has_texture) {
    dict.Set("texture", std::clamp(spec.texture, 0., 1.));
  }
  return base::WriteJson(dict).value();
}

std::optional<space_theme::Colors> SpaceColors(const Space& space) {
  const auto spec = ParseSpaceTheme(space.theme_json);
  if (!spec)
    return std::nullopt;
  return space_theme::Resolve(spec->colors, spec->count, spec->opacity,
                              kMinSpaceOpacity, spec->texture);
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
