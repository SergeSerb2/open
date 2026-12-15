#ifndef OPEN_CONTAINER_COOKIES_H_
#define OPEN_CONTAINER_COOKIES_H_

#include <algorithm>

#include "base/files/file_path.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/prefs/pref_service.h"

namespace open_desktop::container_cookies {

inline constexpr char kPref[] = "open.container_cookie_exceptions";

// Both network context creation and live updates have the partition path.
// Chromium names the leaf with a stable hash of the container ID.
inline bool IsContainer(const base::FilePath& path) {
  return path.DirName().BaseName().value() ==
         FILE_PATH_LITERAL("opencontainer");
}

inline const base::DictValue* Exceptions(const PrefService* prefs,
                                         const base::FilePath& path) {
  return prefs->GetDict(kPref).FindDict(path.BaseName().AsUTF8Unsafe());
}

// Replace only user third-party bypasses. Keep first-party settings and
// higher-priority rules (including managed and extension settings) intact.
inline void Apply(const PrefService* prefs,
                  const base::FilePath& path,
                  ContentSettingsForOneType& rules) {
  using Provider = content_settings::ProviderType;
  const auto wildcard = ContentSettingsPattern::Wildcard();
  std::erase_if(rules, [&](const ContentSettingPatternSource& rule) {
    return rule.source == Provider::kPrefProvider &&
           rule.primary_pattern == wildcard &&
           rule.secondary_pattern != wildcard &&
           rule.GetContentSetting() == CONTENT_SETTING_ALLOW;
  });
  if (const auto* sites = Exceptions(prefs, path)) {
    auto pos = std::ranges::find(rules, Provider::kDefaultProvider,
                                 &ContentSettingPatternSource::source);
    for (const auto [pattern, value] : *sites) {
      pos = rules.emplace(pos, wildcard,
                          ContentSettingsPattern::FromString(pattern),
                          base::Value(static_cast<int>(CONTENT_SETTING_ALLOW)),
                          Provider::kPrefProvider, false);
      ++pos;
    }
  }
}

}  // namespace open_desktop::container_cookies
#endif  // OPEN_CONTAINER_COOKIES_H_
