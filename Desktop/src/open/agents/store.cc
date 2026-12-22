#include "open/agents/store.h"

#include <algorithm>
#include <array>
#include <utility>

#include "base/feature_list.h"
#include "base/i18n/case_conversion.h"
#include "base/i18n/char_iterator.h"
#include "base/i18n/unicodestring.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "crypto/hash.h"
#include "crypto/random.h"
#include "open/agents/agents.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/i18n/unicode/uspoof.h"

namespace open_desktop::agents {
namespace {

constexpr auto kLevels = std::to_array<std::pair<Level, std::string_view>>({
    {Level::kOff, "off"},
    {Level::kRead, "read"},
    {Level::kInteract, "interact"},
    {Level::kFull, "full"},
});
constexpr char kQuiet[] = "quiet";  // An id never has this form.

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

std::vector<Entry> LoadAll(Profile* profile) {
  std::vector<Entry> entries;
  for (const auto [id, value] : profile->GetPrefs()->GetDict(kAgentsPref)) {
    const auto* saved = value.GetIfDict();
    if (!saved) {
      continue;
    }
    auto text = [&](std::string_view key) {
      const auto* found = saved->FindString(key);
      return found ? *found : std::string();
    };
    entries.push_back(
        {.id = id,
         .name = text("name"),
         .level = std::min(ParseLevel(text("level")).value_or(Level::kOff),
                           MostLevel()),
         .key = text("key"),
         .ask = saved->FindBool("ask").value_or(false),
         .program = text("program"),
         .parent = text("parent"),
         .last = saved->FindDouble("last").value_or(0),
         .space = text("space")});
  }
  return entries;
}

std::optional<Entry> Load(Profile* profile, const std::string& id) {
  auto entries = LoadAll(profile);
  const auto found = std::ranges::find(entries, id, &Entry::id);
  return found == entries.end() ? std::nullopt : std::optional(*found);
}

void Save(Profile* profile, const Entry& entry) {
  ScopedDictPrefUpdate update(profile->GetPrefs(), kAgentsPref);
  update->Set(entry.id, base::DictValue()
                            .Set("name", entry.name)
                            .Set("level", LevelName(entry.level))
                            .Set("key", entry.key)
                            .Set("ask", entry.ask)
                            .Set("program", entry.program)
                            .Set("parent", entry.parent)
                            .Set("last", entry.last)
                            .Set("space", entry.space));
}

void Erase(Profile* profile, const std::string& id) {
  ScopedDictPrefUpdate(profile->GetPrefs(), kAgentsPref)->Remove(id);
}

bool AsksNewPrograms(Profile* profile) {
  return !profile->GetPrefs()
              ->GetDict(kAgentsPref)
              .FindBool(kQuiet)
              .value_or(false);
}

void SetAsksNewPrograms(Profile* profile, bool ask) {
  ScopedDictPrefUpdate(profile->GetPrefs(), kAgentsPref)->Set(kQuiet, !ask);
}

std::string NewId() {
  return base::Uuid::GenerateRandomV4().AsLowercaseString();
}

std::string NewKey() {
  return base::HexEncode(crypto::RandBytesAsVector(32));
}

std::string HashKey(std::string_view key) {
  return base::HexEncode(crypto::hash::Sha256(key));
}

std::string CleanText(std::string_view text, size_t max) {
  std::string clean;
  size_t length = 0;
  for (base::i18n::UTF8CharIterator c(text); !c.end(); c.Advance()) {
    const bool space = u_isUWhiteSpace(c.get());
    if (!space && !u_isgraph(c.get())) {
      continue;
    }
    // Quotation marks around this text belong to Open.
    const bool quote =
        u_hasBinaryProperty(c.get(), UCHAR_QUOTATION_MARK) && c.get() != 0x2019;
    if (length == max) {
      return clean + "…";
    }
    if (!space || (!clean.empty() && clean.back() != ' ')) {
      base::WriteUnicodeCharacter(space ? ' ' : quote ? '\'' : c.get(),
                                  &clean);
      ++length;
    }
  }
  base::TrimWhitespaceASCII(clean, base::TRIM_ALL, &clean);
  return clean;
}

bool LookAlike(const std::string& a, const std::string& b) {
  static const USpoofChecker* const checker = [] {
    UErrorCode status = U_ZERO_ERROR;
    return uspoof_open(&status);
  }();
  auto skeleton = [](const std::string& name) {
    // Case and spaces do not make another name.
    std::u16string text =
        base::i18n::FoldCase(base::UTF8ToUTF16(CleanText(name, 200)));
    std::erase(text, u' ');
    UErrorCode status = U_ZERO_ERROR;
    icu::UnicodeString out;
    uspoof_getSkeletonUnicodeString(
        checker, 0, icu::UnicodeString(text.data(), text.size()),
        out, &status);
    return base::i18n::UnicodeStringToString16(out);
  };
  return skeleton(a) == skeleton(b);
}

}  // namespace open_desktop::agents
