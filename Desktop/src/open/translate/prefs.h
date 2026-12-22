#ifndef OPEN_TRANSLATE_PREFS_H_
#define OPEN_TRANSLATE_PREFS_H_

#include <string>
#include <string_view>

class Profile;

namespace open_desktop::translate {

inline constexpr char kEnabledPref[] = "open.translate.enabled";
inline constexpr char kTargetLanguagePref[] = "open.translate.target_language";
inline constexpr char kAlwaysLanguagesPref[] = "open.translate.always_languages";
inline constexpr char kNeverLanguagesPref[] = "open.translate.never_languages";
inline constexpr char kNeverSitesPref[] = "open.translate.never_sites";
inline constexpr char kDiskQuotaMbPref[] = "open.translate.disk_quota_mb";

inline constexpr int kDefaultDiskQuotaMb = 500;
inline constexpr int kMinDiskQuotaMb = 64;
inline constexpr int kMaxDiskQuotaMb = 10240;

// Normalizes a BCP-47 language tag to its lowercase primary language subtag
// (for example "fr-CA" -> "fr", "zh-Hans" -> "zh"). Returns empty string if
// invalid or "und".
std::string NormalizeLanguageCode(std::string_view code);

// Returns the preferred target language for `profile`, falling back to the
// browser UI locale when `open.translate.target_language` is empty.
std::string ResolveTargetLanguage(Profile* profile);

bool IsTranslateEnabled(Profile* profile);
int GetDiskQuotaMb(Profile* profile);

bool HasAlwaysLanguage(Profile* profile, std::string_view lang);
bool HasNeverLanguage(Profile* profile, std::string_view lang);
bool HasNeverSite(Profile* profile, std::string_view host);

// In Private windows (`profile->IsOffTheRecord()`), these are strict no-ops so
// no always/never rule is written to disk.
void SetAlwaysLanguage(Profile* profile, std::string_view lang, bool enabled);
void SetNeverLanguage(Profile* profile, std::string_view lang, bool enabled);
void SetNeverSite(Profile* profile, std::string_view host, bool enabled);

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_PREFS_H_
