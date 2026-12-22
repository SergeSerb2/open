#include "open/agents/store.h"

#include <algorithm>
#include <utility>

#include "base/feature_list.h"
#include "base/i18n/char_iterator.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "crypto/hash.h"
#include "crypto/random.h"
#include "open/agents/agents.h"
#include "third_party/icu/source/common/unicode/uchar.h"

namespace open_desktop::agents {
namespace {

constexpr std::pair<Level, std::string_view> kLevels[] = {
    {Level::kOff, "off"},
    {Level::kRead, "read"},
    {Level::kInteract, "interact"},
    {Level::kFull, "full"},
};
constexpr size_t kMaxName = 40;

BASE_FEATURE(kOpenAgentActions, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace

std::string_view LevelName(Level level) {
  return kLevels[static_cast<size_t>(level)].second;
}

std::optional<Level> ParseLevel(std::string_view name) {
  for (const auto& [level, text] : kLevels) {
    if (text == name) {
      return level;
    }
  }
  return std::nullopt;
}

Level MostLevel() {
  return base::FeatureList::IsEnabled(kOpenAgentActions) ? Level::kFull
                                                         : Level::kRead;
}

std::optional<Entry> Load(Profile* profile, const std::string& name) {
  const auto* saved = profile->GetPrefs()->GetDict(kAgentsPref).FindDict(name);
  if (!saved) {
    return std::nullopt;
  }
  auto text = [&](std::string_view key) {
    const auto* value = saved->FindString(key);
    return value ? *value : std::string();
  };
  return Entry{std::min(ParseLevel(text("level")).value_or(Level::kOff),
                        MostLevel()),
               text("key"),
               text("program"), saved->FindDouble("last").value_or(0),
               text("space")};
}

void Save(Profile* profile, const std::string& name, const Entry& entry) {
  ScopedDictPrefUpdate update(profile->GetPrefs(), kAgentsPref);
  update->Set(name, base::DictValue()
                        .Set("level", LevelName(entry.level))
                        .Set("key", entry.key)
                        .Set("program", entry.program)
                        .Set("last", entry.last)
                        .Set("space", entry.space));
}

std::string NewKey() {
  return base::HexEncode(crypto::RandBytesAsVector(32));
}

std::string HashKey(std::string_view key) {
  return base::HexEncode(crypto::hash::Sha256(key));
}

std::string CleanName(std::string_view name) {
  // No line breaks, invisible characters or text direction changes.
  std::string clean;
  size_t length = 0;
  for (base::i18n::UTF8CharIterator c(name); !c.end() && length < kMaxName;
       c.Advance()) {
    if (c.get() == ' ' || u_isgraph(c.get())) {
      base::WriteUnicodeCharacter(c.get(), &clean);
      ++length;
    }
  }
  base::TrimWhitespaceASCII(clean, base::TRIM_ALL, &clean);
  return clean;
}

}  // namespace open_desktop::agents
