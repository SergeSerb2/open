#include "open/translate/prefs.h"

#include <algorithm>
#include <string>
#include <string_view>

#include "base/strings/string_util.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"

namespace open_desktop::translate {
namespace {

bool ListContains(const base::ListValue& list, std::string_view value) {
  for (const auto& entry : list) {
    if (entry.is_string() && entry.GetString() == value) {
      return true;
    }
  }
  return false;
}

void UpdateListPref(Profile* profile,
                    const char* pref_name,
                    std::string_view value,
                    bool enabled) {
  if (!profile || profile->IsOffTheRecord() || value.empty()) {
    return;
  }
  PrefService* prefs = profile->GetPrefs();
  if (!prefs) {
    return;
  }
  ScopedListPrefUpdate update(prefs, pref_name);
  update->EraseIf([&](const base::Value& entry) {
    return entry.is_string() && entry.GetString() == value;
  });
  if (enabled) {
    update->Append(std::string(value));
  }
}

std::string NormalizeHost(std::string_view host) {
  std::string lower = base::ToLowerASCII(base::TrimWhitespaceASCII(
      host, base::TRIM_ALL));
  while (!lower.empty() && lower.back() == '.') {
    lower.pop_back();
  }
  return lower;
}

}  // namespace

std::string NormalizeLanguageCode(std::string_view code) {
  std::string trimmed = base::ToLowerASCII(
      base::TrimWhitespaceASCII(code, base::TRIM_ALL));
  if (trimmed.empty()) {
    return {};
  }
  const size_t sep = trimmed.find_first_of("-_");
  if (sep != std::string::npos) {
    trimmed.resize(sep);
  }
  if (trimmed.size() < 2 || trimmed.size() > 3 || trimmed == "und") {
    return {};
  }
  for (char c : trimmed) {
    if (!base::IsAsciiLower(c)) {
      return {};
    }
  }
  return trimmed;
}

std::string ResolveTargetLanguage(Profile* profile) {
  if (profile && profile->GetPrefs()) {
    const std::string configured = NormalizeLanguageCode(
        profile->GetPrefs()->GetString(kTargetLanguagePref));
    if (!configured.empty()) {
      return configured;
    }
  }
  if (g_browser_process) {
    const std::string locale_lang =
        NormalizeLanguageCode(g_browser_process->GetApplicationLocale());
    if (!locale_lang.empty()) {
      return locale_lang;
    }
  }
  return "en";
}

bool IsTranslateEnabled(Profile* profile) {
  if (!profile || !profile->GetPrefs()) {
    return false;
  }
  return profile->GetPrefs()->GetBoolean(kEnabledPref);
}

int GetDiskQuotaMb(Profile* profile) {
  if (!profile || !profile->GetPrefs()) {
    return kDefaultDiskQuotaMb;
  }
  const int value = profile->GetPrefs()->GetInteger(kDiskQuotaMbPref);
  return std::clamp(value, kMinDiskQuotaMb, kMaxDiskQuotaMb);
}

bool HasAlwaysLanguage(Profile* profile, std::string_view lang) {
  const std::string norm = NormalizeLanguageCode(lang);
  if (!profile || profile->IsOffTheRecord() || !profile->GetPrefs() ||
      norm.empty()) {
    return false;
  }
  return ListContains(profile->GetPrefs()->GetList(kAlwaysLanguagesPref), norm);
}

bool HasNeverLanguage(Profile* profile, std::string_view lang) {
  const std::string norm = NormalizeLanguageCode(lang);
  if (!profile || profile->IsOffTheRecord() || !profile->GetPrefs() ||
      norm.empty()) {
    return false;
  }
  return ListContains(profile->GetPrefs()->GetList(kNeverLanguagesPref), norm);
}

bool HasNeverSite(Profile* profile, std::string_view host) {
  const std::string norm = NormalizeHost(host);
  if (!profile || profile->IsOffTheRecord() || !profile->GetPrefs() ||
      norm.empty()) {
    return false;
  }
  return ListContains(profile->GetPrefs()->GetList(kNeverSitesPref), norm);
}

void SetAlwaysLanguage(Profile* profile, std::string_view lang, bool enabled) {
  const std::string norm = NormalizeLanguageCode(lang);
  if (norm.empty()) {
    return;
  }
  if (enabled) {
    UpdateListPref(profile, kNeverLanguagesPref, norm, false);
  }
  UpdateListPref(profile, kAlwaysLanguagesPref, norm, enabled);
}

void SetNeverLanguage(Profile* profile, std::string_view lang, bool enabled) {
  const std::string norm = NormalizeLanguageCode(lang);
  if (norm.empty()) {
    return;
  }
  if (enabled) {
    UpdateListPref(profile, kAlwaysLanguagesPref, norm, false);
  }
  UpdateListPref(profile, kNeverLanguagesPref, norm, enabled);
}

void SetNeverSite(Profile* profile, std::string_view host, bool enabled) {
  const std::string norm = NormalizeHost(host);
  if (norm.empty()) {
    return;
  }
  UpdateListPref(profile, kNeverSitesPref, norm, enabled);
}

}  // namespace open_desktop::translate
