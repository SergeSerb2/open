#ifndef OPEN_BOOSTS_H_
#define OPEN_BOOSTS_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/values.h"

class Profile;
namespace content {
class WebContents;
class RenderFrameHost;
}

namespace open_desktop::boosts {

inline constexpr char kBoostsEnabledPref[] = "open.boosts.enabled";
inline constexpr char kBoostsDataPref[] = "open.boosts";

struct BoostEntry {
  std::string id;
  std::string domain;
  std::string name = "My Boost";
  std::string custom_css;
  std::vector<std::string> zap_selectors;
  std::vector<std::string> focus_selectors;
  std::string font_family;
  std::string text_case_override = "none";
  double size_override = 1.0;
  double dot_distance = .91;
  double dot_angle_deg = 131.61;
  double secondary_dot_angle_deg_delta = 55;
  double brightness = 0.5;
  double saturation = 0.5;
  double contrast = 0.75;
  bool enable_color_boost = false;
  bool smart_invert = false;
  bool auto_theme = false;
  bool change_was_made = false;
};

struct StyleChanges {
  std::optional<std::string> custom_css;
  std::optional<std::string> font_family;
  std::optional<std::string> text_case_override;
  std::optional<bool> enable_color_boost;
  std::optional<bool> smart_invert;
  std::optional<bool> auto_theme;
  std::optional<double> size_override;
  std::optional<double> dot_distance;
  std::optional<double> dot_angle_deg;
  std::optional<double> secondary_dot_angle_deg_delta;
  std::optional<double> brightness;
  std::optional<double> saturation;
  std::optional<double> contrast;
  std::optional<std::vector<std::string>> zap_selectors;
  std::optional<std::vector<std::string>> focus_selectors;
};

bool ReadStyleChanges(const base::DictValue& args, StyleChanges& changes);

struct CreateParams : StyleChanges {
  std::string domain;
  std::optional<std::string> name;
  bool active = true;
};

struct UpdateParams : StyleChanges {
  std::optional<std::string> name;
  std::string domain;
  std::string id;
  std::optional<bool> active;
};

struct MutationResult {
  std::string id;
  std::string domain;
  bool active = false;
};

struct SanitizedSharedBoost {
  std::string sanitized_css;
  std::vector<std::string> zap_selectors;
};

bool IsEnabled(Profile* profile);
bool HasActiveBoostForDomain(Profile* profile, std::string_view domain);
std::string NormalizeDomain(std::string_view domain);
std::string SanitizeSharedCSS(std::string_view css);
bool IsSafeSharedSelector(std::string_view selector);
std::optional<SanitizedSharedBoost> ImportShared(
    std::string_view domain,
    std::string_view custom_css,
    const std::vector<std::string>& zap_selectors);

MutationResult Create(Profile* profile, const CreateParams& params);
std::optional<MutationResult> Update(Profile* profile,
                                     const UpdateParams& params);
struct BoostSummary {
  std::string id;
  std::string domain;
  std::string name;
  bool active = false;
};

base::DictValue EditorDefaults();
bool Remove(Profile* profile, const std::string& domain, const std::string& id);
base::DictValue GetState(Profile* profile, std::string_view domain);
std::vector<BoostSummary> ListAll(Profile* profile);

std::string BuildBoostCSS(const BoostEntry& boost);
void ApplyToWebContents(content::WebContents* contents,
                        base::OnceClosure done = {});
void ApplyToSubframe(content::RenderFrameHost* frame);
void ApplyAutoTheme(content::WebContents* contents);
void ApplyToProfileTabs(Profile* profile,
                        std::optional<std::string> domain_filter = std::nullopt,
                        base::OnceClosure done = {});

}  // namespace open_desktop::boosts

#endif  // OPEN_BOOSTS_H_
